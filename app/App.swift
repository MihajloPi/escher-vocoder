// Escher test app: window.
import SwiftUI
import UniformTypeIdentifiers

let eInk = Color(red: 0.106, green: 0.094, blue: 0.078)
let ePaper = Color(red: 0.953, green: 0.925, blue: 0.863)
let eTeal = Color(red: 0.169, green: 0.439, blue: 0.471)
let eRed = Color(red: 0.722, green: 0.282, blue: 0.165)
let eYellow = Color(red: 0.867, green: 0.651, blue: 0.227)

@main
struct EscherApp: App {
    @StateObject private var engine = Engine()
    var body: some Scene {
        WindowGroup("Escher") {
            ContentView().environmentObject(engine)
                .frame(minWidth: 1010, minHeight: 600)
                .onDisappear { engine.stop() }
        }
        .windowResizability(.contentMinSize)
    }
}

struct Panel<Content: View>: View {
    let title: String
    @ViewBuilder var content: Content
    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            Text(title.uppercased()).font(.system(size: 10, weight: .heavy)).kerning(1.2)
            content
        }
        .padding(14)
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        .background(RoundedRectangle(cornerRadius: 14).fill(ePaper))
        .foregroundColor(eInk)
    }
}

/// The channel as the receiver gets it, 24 kHz wide: now, and the last 12 seconds.
struct SpectrumView: View {
    let now: [Float], rows: [[Float]]
    static let lo: Float = -70, hi: Float = 0
    static func level(_ db: Float) -> Float { min(max((db - lo) / (hi - lo), 0), 1) }
    static let map: [UInt32] = (0..<256).map { i in           // ink -> teal -> yellow -> paper
        let stops: [(Float, Float, Float)] = [(27, 24, 20), (43, 112, 120), (221, 166, 58), (243, 236, 220)]
        let t = Float(i) / 255 * 3, k = min(Int(t), 2), f = t - Float(k), a = stops[k], b = stops[k + 1]
        let m = { (x: Float, y: Float) in UInt32(x + f * (y - x)) }
        return m(a.0, b.0) | m(a.1, b.1) << 8 | m(a.2, b.2) << 16 | 255 << 24
    }
    var picture: CGImage? {
        let w = Engine.span, h = Engine.rows
        var px = [UInt32](repeating: SpectrumView.map[0], count: w * h)
        // Dark just under the noise of this moment, bright 35 dB higher.
        let floor = (rows.last?.sorted()[w / 2] ?? -40) - 8
        for (r, row) in rows.reversed().prefix(h).enumerated() {
            for i in 0..<min(w, row.count) { px[r * w + i] = SpectrumView.map[Int(min(max((row[i] - floor) / 35, 0), 1) * 255)] }
        }
        let data = px.withUnsafeBytes { Data($0) }
        guard let p = CGDataProvider(data: data as CFData) else { return nil }
        return CGImage(width: w, height: h, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: w * 4, space: CGColorSpaceCreateDeviceRGB(),
                       bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipLast.rawValue), provider: p, decode: nil, shouldInterpolate: false, intent: .defaultIntent)
    }
    var body: some View {
        Canvas { ctx, size in
            let top = size.height * 0.42, fall = CGRect(x: 0, y: top + 20, width: size.width, height: size.height - top - 20)
            func label(_ t: String, _ x: CGFloat, _ y: CGFloat, _ a: UnitPoint) {
                ctx.draw(Text(t).font(.system(size: 10, design: .monospaced)).foregroundColor(eInk.opacity(0.65)), at: CGPoint(x: x, y: y), anchor: a)
            }
            for db in stride(from: -60, through: 0, by: 20) {
                let y = top * CGFloat(1 - SpectrumView.level(Float(db)))
                ctx.stroke(Path { $0.move(to: CGPoint(x: 0, y: y)); $0.addLine(to: CGPoint(x: size.width, y: y)) }, with: .color(eInk.opacity(0.15)), lineWidth: 1)
                if db < 0 { label("\(db) dB", 2, y - 1, .bottomLeading) }
            }
            if now.count > 1 {
                var line = Path()
                for (i, v) in now.enumerated() {
                    let q = CGPoint(x: CGFloat(i) / CGFloat(now.count - 1) * size.width, y: top * CGFloat(1 - SpectrumView.level(v)))
                    if i == 0 { line.move(to: q) } else { line.addLine(to: q) }
                }
                var area = line
                area.addLine(to: CGPoint(x: size.width, y: top)); area.addLine(to: CGPoint(x: 0, y: top)); area.closeSubpath()
                ctx.fill(area, with: .color(eTeal.opacity(0.25)))
                ctx.stroke(line, with: .color(eTeal), lineWidth: 1.5)
            }
            for k in [-10, -5, 0, 5, 10] {
                let x = (CGFloat(k) + 12) / 24 * size.width
                ctx.stroke(Path { $0.move(to: CGPoint(x: x, y: top)); $0.addLine(to: CGPoint(x: x, y: top + 4)) }, with: .color(eInk), lineWidth: 1)
                label(k == 0 ? "0" : String(format: "%+d kHz", k), x, top + 5, .top)
            }
            if let p = picture { ctx.draw(Image(decorative: p, scale: 1).interpolation(.low), in: fall) }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }
}

struct ContentView: View {
    @EnvironmentObject var e: Engine
    @State private var picking = false
    /// Received voltage into 50 ohms that gives this strength, with a 5 dB noise figure.
    var microvolts: Double { (pow(10, (e.c.cn0 - 169 - 30) / 10) * 50).squareRoot() * 1e6 }
    func row<S: View>(_ name: String, _ value: String, @ViewBuilder _ s: () -> S) -> some View {
        HStack { Text(name).frame(width: 60, alignment: .leading); s(); Text(value).font(.system(size: 12, design: .monospaced)).frame(width: 78, alignment: .trailing) }
    }
    var body: some View {
        let locked = e.status.sync != 0
        HStack(spacing: 8) {
            VStack(spacing: 8) {
                Panel(title: e.c.listen == .fm ? "Ordinary FM (5 kHz deviation) as received: now, and the last 12 seconds" : "Escher as received: now, and the last 12 seconds") {
                    SpectrumView(now: e.spectrum, rows: e.waterfall)
                }
                HStack(spacing: 8) {
                    Panel(title: "Escher receiver") {
                        Text(locked ? "LOCKED" : (e.running ? "SEARCHING" : "STOPPED"))
                            .font(.system(size: 20, weight: .black)).foregroundColor(locked ? eTeal : eRed)
                        Text(locked ? (e.c.speaker ? String(format: "about %.0f dB-Hz", e.status.cn0_db) : String(format: "%.0f dB-Hz   %+.0f Hz", e.status.cn0_db, e.status.freq_offset)) : " ")
                            .font(.system(size: 12, design: .monospaced))
                        Text(locked && e.status.blanked > 0 ? String(format: "noise blanker: %.0f%% of the time", max(1, Double(e.status.blanked) / 10)) : " ")
                            .font(.system(size: 12, design: .monospaced))
                    }
                    Panel(title: "Station heard") {
                        Text(e.heard.isEmpty ? "—" : e.heard).font(.system(size: 20, weight: .black, design: .monospaced))
                    }
                }.frame(height: 122)
            }
            VStack(spacing: 8) {
                Panel(title: "Simulated radio link") {
                    row("Signal", String(format: "%.0f dB-Hz", e.c.cn0)) { Slider(value: $e.c.cn0, in: 26...65) }
                        .help("Signal power over the noise in 1 Hz. The same for Escher and for FM.")
                    Text(String(format: "about %.2f µV on a receiver with a 5 dB noise figure", microvolts))
                        .font(.system(size: 11)).foregroundColor(eInk.opacity(0.65))
                    row("Tuning", String(format: "%+.0f Hz", e.c.tuning)) { Slider(value: $e.c.tuning, in: -8500...8500) }
                    HStack { Text("Fading").frame(width: 60, alignment: .leading); Picker("Fading", selection: $e.c.fading) { ForEach(Fading.allCases, id: \.self) { Text($0.label).tag($0) } }.pickerStyle(.segmented).labelsHidden().frame(width: 374) }
                    HStack { Text("Noise").frame(width: 60, alignment: .leading); Picker("Noise", selection: $e.c.noise) { ForEach(Noise.allCases, id: \.self) { Text($0.label).tag($0) } }.pickerStyle(.segmented).labelsHidden().frame(width: 374) }
                    HStack { Text("Receiver").frame(width: 60, alignment: .leading); Picker("Receiver", selection: $e.c.speaker) { Text("SDR (I/Q)").tag(false); Text("FM radio's loudspeaker").tag(true) }.pickerStyle(.segmented).labelsHidden().frame(width: 374) }
                        .help("What Escher's receiver is given: the signal itself, or the sound an ordinary FM radio makes of it. The radio needs a stronger signal.")
                    Toggle("Hills and buildings: the level drifts by 6 dB", isOn: $e.c.hills)
                    Toggle("Dropouts: no signal for 0.2 s every second", isOn: $e.c.gaps)
                    Toggle("Satellite pass: ISS overhead on 437.8 MHz, not retuned", isOn: $e.c.pass)
                        .help("The frequency slides from 8 kHz high to 8 kHz low in 130 s, then starts again.")
                }
                Panel(title: "Listen to") {
                    Picker("Listen to", selection: $e.c.listen) { ForEach(Listen.allCases, id: \.self) { Text($0.label).tag($0) } }
                        .pickerStyle(.segmented).labelsHidden()
                    if e.hasLite {
                        HStack {
                            Text("Transmit").frame(width: 60, alignment: .leading)
                            Picker("Transmit", selection: $e.c.txLite) { Text("Escher").tag(false); Text("Lite").tag(true) }.pickerStyle(.segmented).labelsHidden()
                            Text("Receive").frame(width: 56, alignment: .leading).padding(.leading, 8)
                            Picker("Receive", selection: $e.c.rxLite) { Text("Escher").tag(false); Text("Lite").tag(true) }.pickerStyle(.segmented).labelsHidden()
                        }.help("The networks that make the signal and the ones that turn it back into speech: the full ones or Escher Lite's. Every pairing works.")
                    }
                    HStack {
                        Button(e.running ? "Stop" : "Start") { e.running ? e.stop() : e.start() }.keyboardShortcut(.space, modifiers: [])
                        Toggle("Microphone", isOn: $e.useMic).help("Use headphones, or the sound goes round in circles")
                        Spacer()
                        TextField("Call", text: $e.c.call).frame(width: 78)
                        TextField("Grid", text: $e.c.grid).frame(width: 74)
                    }
                    HStack {
                        Picker("Voice", selection: $e.voice) { ForEach(e.voices, id: \.self) { Text($0.name).tag(Voice?.some($0)) } }
                            .frame(maxWidth: 260).disabled(e.useMic)
                        Button("Open WAV…") { picking = true }.disabled(e.useMic)
                    }
                    if e.badID { Text("That callsign or grid cannot be sent: nothing is sent beside the voice.").foregroundColor(eRed).font(.caption) }
                    if let err = e.error { Text(err).foregroundColor(eRed).font(.caption) }
                }.frame(height: e.hasLite ? 206 : 174)
            }.frame(width: 470)
        }
        .padding(8)
        .background(eInk)
        .tint(eTeal)
        .preferredColorScheme(.light)
        .onAppear { DispatchQueue.main.asyncAfter(deadline: .now() + 0.3) { NSApp.windows.forEach { $0.makeFirstResponder(nil) } } }      // so that the space bar starts and stops
        .fileImporter(isPresented: $picking, allowedContentTypes: [.audio]) { r in
            if case .success(let url) = r {
                let ok = url.startAccessingSecurityScopedResource()
                e.open(url)
                if ok { url.stopAccessingSecurityScopedResource() }
            }
        }
    }
}
