/* Callsign and grid beside the voice. Two of the voice positions that carry no
 * voice value carry one bit each, as +1 or -1, at the same power as a pilot. A
 * block is 160 bits and repeats for as long as the transmission lasts:
 *   56 information bits: 3 spare (zero), callsign (28), grid locator of 4 or 6
 *      characters (25); all ones = no callsign set
 *   24 check bits (CRC), so that noise is not mistaken for a callsign
 *   rate 1/2, constraint length 7 convolutional code, tail-biting -> 160 bits
 *   interleaved, then scrambled with a fixed sequence
 * The pilots already tell the receiver where it is within 16 frames, so only a
 * few block alignments have to be tried. Soft bits from all repeats are added. */
#define ID_BLOCK 160
#define ID_INFO 56
#define ID_CRC 24
#define ID_K (ID_INFO + ID_CRC)
#define GRID_SUBS 577         /* 24 x 24 subsquares, and "4 characters only" */
#define GRID_NONE (32400u * GRID_SUBS)
static const char A37[] = " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
static const char A27[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ";

static int find(const char *set, char c) { const char *p = c ? strchr(set, c) : NULL; return p ? (int)(p - set) : -1; }
static char upper(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }

/* Returns 0 if the callsign or grid is not of the usual form. */
static int id_pack(const char *call, const char *grid, uint64_t *out) {
    if (!call || !call[0]) { *out = ((uint64_t)1 << ID_INFO) - 1; return 1; }
    char c[7] = "      ";
    size_t n = strlen(call);
    int off = n > 2 && call[2] >= '0' && call[2] <= '9' ? 0 : 1;
    if (n + (size_t)off > 6) return 0;
    for (size_t i = 0; i < n; i++) c[(size_t)off + i] = upper(call[i]);
    int a = find(A37, c[0]), b = find(A37 + 1, c[1]), d = c[2] >= '0' && c[2] <= '9' ? c[2] - '0' : -1;
    if (a < 0 || b < 0 || d < 0) return 0;
    uint64_t v = (uint64_t)((a * 36 + b) * 10 + d);
    for (int i = 3; i < 6; i++) { int k = find(A27, c[i]); if (k < 0) return 0; v = v * 27 + (uint64_t)k; }
    uint32_t g = GRID_NONE;
    size_t l = grid ? strlen(grid) : 0;
    if (l) {
        if (l != 4 && l != 6) return 0;
        int q[6] = {0};
        for (size_t i = 0; i < l; i++) {
            q[i] = i == 2 || i == 3 ? grid[i] - '0' : upper(grid[i]) - 'A';
            if (q[i] < 0 || q[i] >= (i < 2 ? 18 : i < 4 ? 10 : 24)) return 0;
        }
        g = (uint32_t)((q[0] * 18 + q[1]) * 100 + q[2] * 10 + q[3]) * GRID_SUBS + (l == 6 ? (uint32_t)(q[4] * 24 + q[5]) : GRID_SUBS - 1);
    }
    *out = v << 25 | g;
    return 1;
}

static int id_unpack(uint64_t v, char *call, char *grid) {
    call[0] = grid[0] = 0;
    if (v == ((uint64_t)1 << ID_INFO) - 1) return 1;
    uint32_t g = (uint32_t)(v & 0x1FFFFFF);
    uint64_t n = v >> 25;
    char s[7] = {0};
    for (int i = 5; i >= 3; i--) { s[i] = A27[n % 27]; n /= 27; }
    s[2] = (char)('0' + n % 10); n /= 10;
    s[1] = A37[1 + n % 36]; n /= 36;
    if (n > 36 || g > GRID_NONE) return 0;
    s[0] = A37[n];
    int a = s[0] == ' ', b = 5;
    while (b > a && s[b] == ' ') b--;
    memcpy(call, s + a, (size_t)(b - a + 1)); call[b - a + 1] = 0;
    if (g == GRID_NONE) return 1;
    uint32_t sub = g % GRID_SUBS; g /= GRID_SUBS;
    grid[0] = (char)('A' + g / 1800); grid[1] = (char)('A' + g / 100 % 18); grid[2] = (char)('0' + g % 100 / 10); grid[3] = (char)('0' + g % 10);
    grid[4] = sub < GRID_SUBS - 1 ? (char)('A' + sub / 24) : 0; grid[5] = (char)('A' + sub % 24); grid[6] = 0;
    return 1;
}

static uint32_t id_crc(uint64_t v) {
    uint32_t r = 0xB704CE;
    for (int i = ID_INFO - 1; i >= 0; i--) {
        uint32_t top = (r >> 23 ^ (uint32_t)(v >> i)) & 1;
        r = (r << 1) & 0xFFFFFF;
        if (top) r ^= 0x864CFB;
    }
    return r;
}

static int parity(int v) { v ^= v >> 4; v ^= v >> 2; v ^= v >> 1; return v & 1; }

static void id_scramble(float *s) {
    int r = 0x15A;
    for (int i = 0; i < ID_BLOCK; i++) { s[i] = 1.0f - 2.0f * (float)(r & 1); r = r >> 1 | ((r ^ r >> 4) & 1) << 8; }
}

int escher_tx_set_id(escher_t *m, const char *call, const char *grid) {
    uint64_t v;
    int bit[ID_K], ok = id_pack(call, grid, &v);
    if (!ok) id_pack("", "", &v);
    uint32_t c = id_crc(v);
    for (int i = 0; i < ID_INFO; i++) bit[i] = (int)(v >> (ID_INFO - 1 - i) & 1);
    for (int i = 0; i < ID_CRC; i++) bit[ID_INFO + i] = (int)(c >> (ID_CRC - 1 - i) & 1);
    float scr[ID_BLOCK];
    id_scramble(scr);
    for (int i = 0; i < ID_K; i++) {
        int r = 0;
        for (int k = 0; k < 7; k++) r |= bit[(i - k + ID_K) % ID_K] << k;
        int a = 2 * i * 57 % ID_BLOCK, b = (2 * i + 1) * 57 % ID_BLOCK;
        m->id_bits[a] = (float)(1 - 2 * parity(r & 0133)) * scr[a];
        m->id_bits[b] = (float)(1 - 2 * parity(r & 0171)) * scr[b];
    }
    return ok ? 0 : -1;
}

typedef struct { float sum[ID_BLOCK]; long count, next; int found; char call[12], grid[8]; } id_reader;

static void id_reset(id_reader *r) { memset(r, 0, sizeof *r); r->next = -1; }

static int id_decode(const float *soft, char *call, char *grid) {
    static const int WR = 3;
    float m[64] = {0}, t[64];
    uint8_t back[3 * ID_K][64];
    for (int i = 0; i < WR * ID_K; i++) {
        const float *l = soft + 2 * (i % ID_K);
        for (int s = 0; s < 64; s++) {
            float best = 0;
            for (int q = 0; q < 2; q++) {
                int from = s >> 1 | q << 5, reg = from << 1 | (s & 1);
                float c = m[from] + (float)(1 - 2 * parity(reg & 0133)) * l[0] + (float)(1 - 2 * parity(reg & 0171)) * l[1];
                if (!q || c > best) { best = c; back[i][s] = (uint8_t)from; }
            }
            t[s] = best;
        }
        memcpy(m, t, sizeof m);
    }
    int s = 0, bit[ID_K];
    for (int i = 1; i < 64; i++) if (m[i] > m[s]) s = i;
    for (int i = WR * ID_K - 1; i >= ID_K; i--) { if (i < 2 * ID_K) bit[i - ID_K] = s & 1; s = back[i][s]; }
    uint64_t v = 0;
    uint32_t c = 0;
    for (int i = 0; i < ID_INFO; i++) v = v << 1 | (uint64_t)bit[i];
    for (int i = 0; i < ID_CRC; i++) c = c << 1 | (uint32_t)bit[ID_INFO + i];
    return id_crc(v) == c && id_unpack(v, call, grid);
}

/* One received frame: its number, the two soft bits, their log10 SNR. */
static void id_push(id_reader *r, long frame, const float *x, const float *csi) {
    if (frame != r->next) id_reset(r);
    r->next = frame + 1;
    for (int i = 0; i < NDATA; i++)
        r->sum[(frame * NDATA + i) % ID_BLOCK] += x[i] * (1 + powf(10, csi[i]) * USED / (NV - NDATA));
    r->count++;
    if (r->found || r->count < ID_BLOCK / NDATA / 2 || r->count % 8) return;
    float scr[ID_BLOCK], soft[ID_BLOCK];
    id_scramble(scr);
    for (int k = 0; k < ID_BLOCK; k += SUP * NDATA) {        /* where in the block did the lock start? */
        for (int i = 0; i < ID_BLOCK; i++) { int j = i * 57 % ID_BLOCK; soft[i] = r->sum[(j + k) % ID_BLOCK] * scr[j]; }
        if (id_decode(soft, r->call, r->grid)) { r->found = 1; return; }
    }
    r->call[0] = r->grid[0] = 0;
}
