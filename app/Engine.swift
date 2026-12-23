// Escher test app: audio engine. Speech -> Escher transmitter -> simulated
// radio link -> Escher receiver -> speaker, all in real time. Transmitter and
// receiver each use the full networks or Escher Lite's: any pairing works.
import AVFoundation
import CEscher
import SwiftUI

final class Ring {
    private var buf: [Float]
    private var r = 0, w = 0, n = 0
    private let lock = NSLock()
    init(_ size: Int) { buf = [Float](repeating: 0, count: size) }
    var count: Int { lock.lock(); defer { lock.unlock() }; return n }
    func push(_ p: UnsafePointer<Float>, _ c: Int) {
        lock.lock(); defer { lock.unlock() }
        for i in 0..<c where n < buf.count { buf[w] = p[i]; w = (w + 1) % buf.count; n += 1 }
    }
    func pop(_ p: UnsafeMutablePointer<Float>, _ c: Int) -> Int {
        lock.lock(); defer { lock.unlock() }
        let k = min(c, n)
        for i in 0..<k { p[i] = buf[r]; r = (r + 1) % buf.count }
        n -= k
        return k
    }
    func clear() { lock.lock(); r = 0; w = 0; n = 0; lock.unlock() }
}

enum Listen: Int, CaseIterable { case escher, fm, original, onAir
    var label: String { ["Escher", "FM, 5 kHz", "Original", "Escher on air"][rawValue] } }
enum Fading: Int, CaseIterable { case none, walking, car2m, car70cm, aircraft
    var label: String { ["Steady", "Walking", "Car, 2 m", "Car, 70 cm", "Aircraft"][rawValue] }
    var hz: Float { [0, 2, 13, 40, 120][rawValue] } }
enum Noise: Int, CaseIterable { case plain, ignition, powerLine
    var label: String { ["Plain noise", "Ignition", "Power line"][rawValue] } }
struct Voice: Hashable { let name: String; let url: URL }

/// Everything the audio thread needs to know, copied as a whole.
struct Controls: Equatable {
    var cn0 = 43.0, tuning = 0.0, fading = Fading.none, hills = false, gaps = false, pass = false, noise = Noise.plain
    var speaker = false                           // receive from an FM radio's loudspeaker, not from I/Q
    var listen = Listen.escher, call = "W1AW", grid = "FN31PR"
    var txLite = false, rxLite = false            // Escher Lite's networks to transmit, to receive
}

final class Engine: ObservableObject {
    static let step = 960                         // speech samples worked on at a time, 60 ms
    static let span = 512                         // points in the spectrum, 24 kHz wide
    static let rows = 100                         // of the waterfall, 12 s
    @Published var c = Controls() { didSet { plock.lock(); shared = c; plock.unlock() } }
    private var shared = Controls()
    private let plock = NSLock()
    @Published var useMic = false { didSet { if running { stop(); start() } } }
    @Published var voices: [Voice] = []
    @Published var voice: Voice? { didSet { if voice != oldValue, let v = voice { play(v) } } }
    // status
    @Published var running = false
    @Published var status = escher_status_t()
    @Published var heard = ""
    @Published var badID = false
    @Published var spectrum: [Float] = []
    @Published var waterfall: [[Float]] = []      // newest last
    @Published var error: String?

    private var codec: OpaquePointer?, lite: OpaquePointer?     // the full networks; Escher Lite's, if the app has them
    var hasLite: Bool { lite != nil }
    private var link: OpaquePointer?, linkFM: OpaquePointer?
    private var passTime = 0.0
    private var fm: OpaquePointer?, monitor: OpaquePointer?, radio: OpaquePointer?
    private let audio = AVAudioEngine()
    private var source: AVAudioSourceNode?
    private let outRing = Ring(16000 * 2), micRing = Ring(16000 * 2)
    private var sample: [Float] = []              // guarded by plock, like samplePos
    private var samplePos = 0
    private var worker: Thread?
    private var micConverter: AVAudioConverter?
    private var opened: [URL: [Float]] = [:]

    init() {
        guard let w = Bundle.main.path(forResource: "escher", ofType: "bin"), let e = escher_open(w) else {
            error = "Cannot load the model weights (escher.bin)."
            return
        }
        codec = e
        if let w = Bundle.main.path(forResource: "escher_lite", ofType: "bin") { lite = escher_open(w) }
        link = radiosim_open(1); linkFM = radiosim_open(1)          // same seed: the same fading for both
        fm = fmvoice_open(5000); monitor = fmvoice_open(2500); radio = fmradio_open()
        if let s = Bundle.main.url(forResource: "sample", withExtension: "wav") { voices.append(Voice(name: "Sample", url: s)) }
        let clips = Bundle.main.urls(forResourcesWithExtension: "wav", subdirectory: "voices") ?? []
        for u in clips.sorted(by: { $0.lastPathComponent < $1.lastPathComponent }) {
            voices.append(Voice(name: u.deletingPathExtension().lastPathComponent.replacingOccurrences(of: "_", with: " "), url: u))
        }
        // For automated checks: ESCHER_AUTOSTART=1 starts at launch, ESCHER_MUTE=1 keeps it silent.
        let env = ProcessInfo.processInfo.environment
        if env["ESCHER_MUTE"] != nil { audio.mainMixerNode.outputVolume = 0 }
        if let v = env["ESCHER_CN0"], let d = Double(v) { c.cn0 = d }
        if env["ESCHER_PASS"] != nil { c.pass = true }
        if let v = env["ESCHER_TUNING"], let d = Double(v) { c.tuning = d }
        if let v = env["ESCHER_FADING"], let i = Int(v), let f = Fading(rawValue: i) { c.fading = f }
        if let v = env["ESCHER_NOISE"], let i = Int(v), let n = Noise(rawValue: i) { c.noise = n }
        if env["ESCHER_SPEAKER"] != nil { c.speaker = true }
        if env["ESCHER_TX_LITE"] != nil { c.txLite = true }
        if env["ESCHER_RX_LITE"] != nil { c.rxLite = true }
        if let v = env["ESCHER_LISTEN"], let i = Int(v), let l = Listen(rawValue: i) { c.listen = l }
        shared = c                                // didSet does not run inside init
        if let v = voices.first { voice = v; play(v) }
        if env["ESCHER_AUTOSTART"] != nil { DispatchQueue.main.async { self.start() } }
    }

    static func load(_ url: URL) -> [Float] {
        guard let f = try? AVAudioFile(forReading: url),
              let fmt = AVAudioFormat(commonFormat: .pcmFormatFloat32, sampleRate: 16000, channels: 1, interleaved: false),
              let inBuf = AVAudioPCMBuffer(pcmFormat: f.processingFormat, frameCapacity: AVAudioFrameCount(f.length)),
              (try? f.read(into: inBuf)) != nil,
              let conv = AVAudioConverter(from: f.processingFormat, to: fmt) else { return [] }
        let cap = AVAudioFrameCount(Double(f.length) * 16000 / f.processingFormat.sampleRate) + 1024
        guard let out = AVAudioPCMBuffer(pcmFormat: fmt, frameCapacity: cap) else { return [] }
        var done = false
        conv.convert(to: out, error: nil) { _, status in
            if done { status.pointee = .endOfStream; return nil }
            done = true; status.pointee = .haveData; return inBuf
        }
        return Array(UnsafeBufferPointer(start: out.floatChannelData![0], count: Int(out.frameLength)))
    }

    func open(_ url: URL) {
        let s = Engine.load(url)
        guard s.count > 16000 else { error = "That file could not be read, or is shorter than a second."; return }
        error = nil
        let v = Voice(name: url.deletingPathExtension().lastPathComponent, url: url)
        opened[url] = s                           // keep the audio: access to the file ends when this returns
        if !voices.contains(v) { voices.append(v) }
        if voice == v { play(v) } else { voice = v }
    }

    private func play(_ v: Voice) {
        let s = opened[v.url] ?? Engine.load(v.url)
        plock.lock(); sample = s; samplePos = 0; plock.unlock()
    }

    func start() {
        guard codec != nil, !running else { return }
        let fmt = AVAudioFormat(commonFormat: .pcmFormatFloat32, sampleRate: 16000, channels: 1, interleaved: false)!
        outRing.clear(); micRing.clear()
        let ring = outRing
        let src = AVAudioSourceNode(format: fmt) { _, _, frames, abl in
            let p = UnsafeMutableAudioBufferListPointer(abl)[0].mData!.assumingMemoryBound(to: Float.self)
            let got = ring.pop(p, Int(frames))
            for i in got..<Int(frames) { p[i] = 0 }
            return noErr
        }
        source = src
        audio.attach(src)
        audio.connect(src, to: audio.mainMixerNode, format: fmt)
        if useMic {
            let input = audio.inputNode
            let inFmt = input.outputFormat(forBus: 0)
            micConverter = AVAudioConverter(from: inFmt, to: fmt)
            let mic = micRing
            input.installTap(onBus: 0, bufferSize: 2048, format: inFmt) { [weak self] buf, _ in
                guard let conv = self?.micConverter else { return }
                let cap = AVAudioFrameCount(Double(buf.frameLength) * 16000 / inFmt.sampleRate) + 64
                guard let out = AVAudioPCMBuffer(pcmFormat: fmt, frameCapacity: cap) else { return }
                var done = false
                conv.convert(to: out, error: nil) { _, status in
                    if done { status.pointee = .noDataNow; return nil }
                    done = true; status.pointee = .haveData; return buf
                }
                mic.push(out.floatChannelData![0], Int(out.frameLength))
            }
        }
        do { try audio.start() } catch {
            self.error = "Audio could not start: \(error.localizedDescription)"
            if useMic { audio.inputNode.removeTap(onBus: 0) }
            audio.detach(src); source = nil
            return
        }
        error = nil
        escher_tx_reset(codec); escher_rx_reset(codec)
        if lite != nil { escher_tx_reset(lite); escher_rx_reset(lite) }
        heard = ""; waterfall.removeAll()
        running = true
        let t = Thread { [weak self] in self?.work() }
        t.qualityOfService = .userInteractive
        t.stackSize = 4 << 20
        worker = t
        t.start()
    }

    func stop() {
        guard running else { return }
        running = false
        while worker?.isFinished == false { usleep(5000) }
        if useMic || micConverter != nil { audio.inputNode.removeTap(onBus: 0); micConverter = nil }
        audio.stop()
        if let s = source { audio.detach(s); source = nil }
        status = escher_status_t()
    }

    private func work() {
        let step = Engine.step, nsig = step * 3 / 2
        var speech = [Float](repeating: 0, count: step), out = speech
        var dev = [Float](repeating: 0, count: nsig + 720)
        var iq = [Float](repeating: 0, count: 2 * (nsig + 720)), iqFM = iq
        var rx = [Float](repeating: 0, count: 2 * (nsig + 720) + 24000)      // ESCHER_RX_MAX_OUT
        var db = [Float](repeating: 0, count: Engine.span), audible = [Float](repeating: 0, count: nsig + 720)
        var queue: [Float] = [], flowing = false   // speech from the receiver, waiting to be played
        var phase = 0.0, st = escher_status_t(), id = ("", "\u{0}")
        var view = [Float](repeating: 0, count: 4 * nsig), turn = 0         // the last 120 ms, for the spectrum
        plock.lock(); var wasTx = shared.txLite, wasRx = shared.rxLite; plock.unlock()
        while running {
            if outRing.count > 16000 * 16 / 100 { usleep(4000); continue }
            if useMic {
                if micRing.count < step { usleep(4000); continue }
                _ = micRing.pop(&speech, step)
            } else {
                plock.lock()
                let have = sample.count >= step
                if have { for i in 0..<step { speech[i] = sample[samplePos]; samplePos = (samplePos + 1) % sample.count } }
                plock.unlock()
                if !have { usleep(20000); continue }
            }
            plock.lock(); let p = shared; plock.unlock()
            var bad: Bool?
            // Which networks send and which receive. The other pair starts afresh when it is chosen.
            let tx = p.txLite && lite != nil ? lite : codec, rxc = p.rxLite && lite != nil ? lite : codec
            if p.txLite != wasTx { escher_tx_reset(tx); id = ("", "\u{0}"); wasTx = p.txLite }
            if p.rxLite != wasRx { escher_rx_reset(rxc); queue.removeAll(); flowing = false; wasRx = p.rxLite }
            if id != (p.call, p.grid) {
                bad = escher_tx_set_id(tx, p.call.trimmingCharacters(in: .whitespaces), p.grid.trimmingCharacters(in: .whitespaces)) != 0
                id = (p.call, p.grid)
            }
            // The ISS straight overhead, 420 km up at 7.4 km/s, heard on 437.8 MHz: the middle 130 s, over and over.
            passTime = p.pass ? (passTime + Double(nsig) / 24000).truncatingRemainder(dividingBy: 130) : 0
            let along = 7400 * (passTime - 65), slide = p.pass ? -437.8e6 / 2.998e8 * 7400 * along / (420e3 * 420e3 + along * along).squareRoot() : 0
            var set = radiosim_set_t(cn0_db: Float(p.cn0), tuning_hz: Float(p.tuning + slide), fade_hz: p.fading.hz,
                                     hills: p.hills ? 1 : 0, gaps: p.gaps ? 1 : 0, noise: Int32(p.noise.rawValue))
            let n = Int(escher_tx(tx, speech, Int32(step), &dev))
            escher_fm(dev, Int32(n), &phase, &iq)
            radiosim_run(link, &set, &iq, Int32(n))
            let k: Int
            if p.speaker { fmradio_rx(radio, iq, Int32(n), &audible); k = Int(escher_rx_audio(rxc, audible, Int32(n), &rx)) }
            else { k = Int(escher_rx(rxc, iq, Int32(n), &rx)) }
            fmvoice_tx(fm, speech, Int32(step), &iqFM)
            radiosim_run(linkFM, &set, &iqFM, Int32(nsig))
            // The receiver hands over speech in lumps; play it evenly, one step behind.
            queue.append(contentsOf: rx[0..<k])
            if queue.count > 6 * step { queue.removeFirst(queue.count - 2 * step) }
            if !flowing && queue.count >= 2 * step { flowing = true }
            for i in 0..<step { out[i] = 0 }
            if flowing {
                let m = min(step, queue.count)
                for i in 0..<m { out[i] = queue[i] }
                queue.removeFirst(m)
                if queue.isEmpty { flowing = false }
            }
            switch p.listen {
            case .escher: break
            case .fm: fmvoice_rx(fm, iqFM, Int32(nsig), &out, 0)
            case .original: out = speech
            case .onAir: fmvoice_rx(monitor, iq, Int32(n), &out, 1)
            }
            outRing.push(out, step)
            view.removeFirst(2 * nsig)
            view.append(contentsOf: (p.listen == .fm ? iqFM : iq)[0..<2 * nsig])
            turn ^= 1
            if turn == 1 && bad == nil { continue }                         // the window is redrawn every 120 ms
            radiosim_spectrum(view, &db)
            escher_rx_status(rxc, &st)
            let s = st, row = db
            let call = withUnsafeBytes(of: s.callsign) { String(cString: $0.bindMemory(to: CChar.self).baseAddress!) }
            let grid = withUnsafeBytes(of: s.grid) { String(cString: $0.bindMemory(to: CChar.self).baseAddress!) }
            DispatchQueue.main.async {
                guard self.running else { return }
                self.status = s
                self.heard = call.isEmpty ? "" : call + (grid.isEmpty ? "" : "  " + grid)
                if let b = bad { self.badID = b }
                self.spectrum = row
                self.waterfall.append(row)
                if self.waterfall.count > Engine.rows { self.waterfall.removeFirst() }
            }
        }
    }
}
