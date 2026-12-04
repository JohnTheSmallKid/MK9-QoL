#include "swf_patch.h"

#include <math.h>
#include <string.h>
#include <string>
#include <algorithm>

namespace swf_patch {

namespace {

// Video screen in ui_s_options, sprite 116.
const uint16_t VIDEO_SPRITE = 116;
const uint16_t OPTION_ROW = 63;   // character of an option row ("< HIGH >")

// The rows by depth, slider1 (depth 211) to slider10 (depth 25), and the y
// they end up at after the intro (Flash units).
struct Row {
    uint16_t depth;
    double final_y;
};
const Row ROWS[10] = {{211, -80}, {189, -40}, {167, 0}, {145, 40}, {125, 81},
                      {105, 121}, {85, 161},  {65, 201}, {45, 241},  {25, 281}};
// Top to bottom with ours in (-1 and -2 are the new rows).
const int SCREEN_ORDER[12] = {0, -1, -2, 1, 2, 3, 4, 5, 6, 7, 8, 9};
const double FIRST_Y = -80, LAST_Y = 281, NEW_GAP = 36;

// The new rows animate in like slider2 and slider3, where they sit now.
const uint16_t NEW_DEPTH[2] = {300, 301};
const uint16_t TIMING_FROM[2] = {189, 167};
const char *NEW_NAME[2] = {"slider11", "slider12"};

const uint16_t PANEL_DEPTH = 8, HEADER_DEPTH = 23;
const double PANEL_STRETCH = 1.075, PANEL_CENTRE = 125;   // panel's own units

struct BitReader {
    const uint8_t *data;
    size_t bit;
    uint32_t U(int n)
    {
        uint32_t v = 0;
        for (int i = 0; i < n; ++i, ++bit)
            v = (v << 1) | ((data[bit >> 3] >> (7 - (bit & 7))) & 1);
        return v;
    }
    int32_t S(int n)
    {
        uint32_t v = U(n);
        if (n && (v >> (n - 1)) & 1)
            v |= ~0u << n;
        return static_cast<int32_t>(v);
    }
    size_t Bytes() const { return (bit + 7) >> 3; }
};

struct BitWriter {
    std::vector<uint8_t> &out;
    size_t bit;
    explicit BitWriter(std::vector<uint8_t> &o) : out(o), bit(o.size() * 8) {}
    void U(uint32_t v, int n)
    {
        for (int i = n - 1; i >= 0; --i, ++bit) {
            if ((bit & 7) == 0)
                out.push_back(0);
            if ((v >> i) & 1)
                out.back() |= static_cast<uint8_t>(0x80 >> (bit & 7));
        }
    }
};

int BitsFor(int32_t v)   // signed
{
    int n = 1;
    while (n < 31 && (v < -(1 << (n - 1)) || v >= (1 << (n - 1))))
        ++n;
    return n;
}

struct Matrix {
    bool scale = false, rotate = false;
    int32_t sx = 65536, sy = 65536, r0 = 0, r1 = 0, tx = 0, ty = 0;   // 16.16 and twips
};

Matrix ReadMatrix(const uint8_t *data, size_t *bytes)
{
    BitReader r = {data, 0};
    Matrix m;
    if ((m.scale = r.U(1) != 0)) {
        int n = r.U(5);
        m.sx = r.S(n);
        m.sy = r.S(n);
    }
    if ((m.rotate = r.U(1) != 0)) {
        int n = r.U(5);
        m.r0 = r.S(n);
        m.r1 = r.S(n);
    }
    int n = r.U(5);
    m.tx = r.S(n);
    m.ty = r.S(n);
    *bytes = r.Bytes();
    return m;
}

void WriteMatrix(std::vector<uint8_t> &out, const Matrix &m)
{
    BitWriter w(out);
    w.U(m.scale, 1);
    if (m.scale) {
        int n = BitsFor(m.sx) > BitsFor(m.sy) ? BitsFor(m.sx) : BitsFor(m.sy);
        w.U(n, 5);
        w.U(static_cast<uint32_t>(m.sx), n);
        w.U(static_cast<uint32_t>(m.sy), n);
    }
    w.U(m.rotate, 1);
    if (m.rotate) {
        int n = BitsFor(m.r0) > BitsFor(m.r1) ? BitsFor(m.r0) : BitsFor(m.r1);
        w.U(n, 5);
        w.U(static_cast<uint32_t>(m.r0), n);
        w.U(static_cast<uint32_t>(m.r1), n);
    }
    int n = BitsFor(m.tx) > BitsFor(m.ty) ? BitsFor(m.tx) : BitsFor(m.ty);
    if (m.tx == 0 && m.ty == 0)
        n = 0;
    w.U(n, 5);
    w.U(static_cast<uint32_t>(m.tx), n);
    w.U(static_cast<uint32_t>(m.ty), n);
}

struct Tag {
    uint16_t code;
    const uint8_t *body;
    uint32_t length;
    size_t total;   // with header
};

bool ReadTag(const uint8_t *p, const uint8_t *end, Tag *tag)
{
    if (end - p < 2)
        return false;
    uint16_t header = static_cast<uint16_t>(p[0] | (p[1] << 8));
    tag->code = header >> 6;
    uint32_t length = header & 63;
    size_t head = 2;
    if (length == 63) {
        if (end - p < 6)
            return false;
        length = p[2] | (p[3] << 8) | (p[4] << 16) | (static_cast<uint32_t>(p[5]) << 24);
        head = 6;
    }
    if (static_cast<size_t>(end - p) < head + length)
        return false;
    tag->body = p + head;
    tag->length = length;
    tag->total = head + length;
    return true;
}

void WriteTag(std::vector<uint8_t> &out, uint16_t code, const std::vector<uint8_t> &body, bool long_form = false)
{
    uint32_t length = static_cast<uint32_t>(body.size());
    if (length < 63 && !long_form) {
        uint16_t h = static_cast<uint16_t>((code << 6) | length);
        out.push_back(h & 0xFF);
        out.push_back(h >> 8);
    } else {
        uint16_t h = static_cast<uint16_t>((code << 6) | 63);
        out.push_back(h & 0xFF);
        out.push_back(h >> 8);
        for (int i = 0; i < 4; ++i)
            out.push_back((length >> (8 * i)) & 0xFF);
    }
    out.insert(out.end(), body.begin(), body.end());
}

const uint16_t TAG_SHOW_FRAME = 1, TAG_PLACE2 = 26, TAG_REMOVE2 = 28, TAG_SPRITE = 39, TAG_PLACE3 = 70;
const uint8_t PLACE_MOVE = 1, PLACE_CHAR = 2, PLACE_MATRIX = 4, PLACE_CXFORM = 8, PLACE_RATIO = 16,
              PLACE_NAME = 32;

// PlaceObject2, split up enough to change the character, matrix and name.
struct Place {
    uint8_t flags;
    uint16_t depth;
    uint16_t character;
    Matrix matrix;
    std::vector<uint8_t> after_matrix_before_name;   // cxform, ratio
    std::string name;
    std::vector<uint8_t> rest;                        // clip depth, actions
};

bool ParsePlace(const Tag &tag, Place *place)
{
    const uint8_t *p = tag.body, *end = tag.body + tag.length;
    if (tag.length < 3)
        return false;
    place->flags = p[0];
    place->depth = static_cast<uint16_t>(p[1] | (p[2] << 8));
    p += 3;
    place->character = 0;
    if (place->flags & PLACE_CHAR) {
        place->character = static_cast<uint16_t>(p[0] | (p[1] << 8));
        p += 2;
    }
    if (place->flags & PLACE_MATRIX) {
        size_t bytes;
        place->matrix = ReadMatrix(p, &bytes);
        p += bytes;
    }
    const uint8_t *keep = p;
    if (place->flags & PLACE_CXFORM) {   // CXFORMWITHALPHA
        BitReader r = {p, 0};
        bool add = r.U(1) != 0, mult = r.U(1) != 0;
        int n = r.U(4);
        for (int i = 0; i < (add ? 4 : 0) + (mult ? 4 : 0); ++i)
            r.S(n);
        p += r.Bytes();
    }
    if (place->flags & PLACE_RATIO)
        p += 2;
    place->after_matrix_before_name.assign(keep, p);
    place->name.clear();
    if (place->flags & PLACE_NAME) {
        const uint8_t *z = static_cast<const uint8_t *>(memchr(p, 0, end - p));
        if (!z)
            return false;
        place->name.assign(reinterpret_cast<const char *>(p), z - p);
        p = z + 1;
    }
    if (p > end)
        return false;
    place->rest.assign(p, end);
    return true;
}

std::vector<uint8_t> BuildPlace(const Place &place)
{
    std::vector<uint8_t> body;
    body.push_back(place.flags);
    body.push_back(place.depth & 0xFF);
    body.push_back(place.depth >> 8);
    if (place.flags & PLACE_CHAR) {
        body.push_back(place.character & 0xFF);
        body.push_back(place.character >> 8);
    }
    if (place.flags & PLACE_MATRIX)
        WriteMatrix(body, place.matrix);
    body.insert(body.end(), place.after_matrix_before_name.begin(), place.after_matrix_before_name.end());
    if (place.flags & PLACE_NAME) {
        body.insert(body.end(), place.name.begin(), place.name.end());
        body.push_back(0);
    }
    body.insert(body.end(), place.rest.begin(), place.rest.end());
    return body;
}

int32_t Twips(double units) { return static_cast<int32_t>(lround(units * 20.0)); }

double NewY(int screen_index)
{
    double total = 11 * NEW_GAP, old_total = LAST_Y - FIRST_Y;
    return FIRST_Y + (old_total - total) / 2 + screen_index * NEW_GAP;
}

// How far each row's placements move (twips), by depth; 0 = not a row.
int32_t RowShift(uint16_t depth)
{
    for (int i = 0; i < 12; ++i) {
        int row = SCREEN_ORDER[i];
        if (row >= 0 && ROWS[row].depth == depth)
            return Twips(NewY(i) - ROWS[row].final_y);
    }
    return 0;
}

bool IsRowDepth(uint16_t depth)
{
    for (const Row &row : ROWS)
        if (row.depth == depth)
            return true;
    return false;
}

// Stretch the panel's y by PANEL_STRETCH around its middle.
void Stretch(Matrix &m)
{
    double s = PANEL_STRETCH, c = PANEL_CENTRE * 20.0;
    double d = m.sy / 65536.0, k = m.r1 / 65536.0;   // y-scale, and x-from-y skew
    m.scale = true;
    m.sy = static_cast<int32_t>(lround(m.sy * s));
    m.ty += static_cast<int32_t>(lround(d * c * (1 - s)));
    if (m.rotate) {
        m.r1 = static_cast<int32_t>(lround(m.r1 * s));
        m.tx += static_cast<int32_t>(lround(k * c * (1 - s)));
    }
}

// Rewrites the Video screen's timeline, false if it's not the one we know.
bool RewriteVideoSprite(const uint8_t *body, uint32_t length, std::vector<uint8_t> &out)
{
    if (length < 4)
        return false;
    out.assign(body, body + 4);   // sprite id, frame count
    const uint8_t *p = body + 4, *end = body + length;
    int rows_seen = 0, header_seen = 0, panel_seen = 0;
    Tag tag;
    while (p < end && ReadTag(p, end, &tag)) {
        p += tag.total;
        if (tag.code == TAG_PLACE3)
            return false;
        if (tag.code != TAG_PLACE2) {
            if (tag.code == TAG_REMOVE2 && tag.length >= 2) {
                uint16_t depth = static_cast<uint16_t>(tag.body[0] | (tag.body[1] << 8));
                for (int n = 0; n < 2; ++n)
                    if (depth == TIMING_FROM[n]) {
                        std::vector<uint8_t> b = {static_cast<uint8_t>(NEW_DEPTH[n] & 0xFF),
                                                  static_cast<uint8_t>(NEW_DEPTH[n] >> 8)};
                        WriteTag(out, TAG_REMOVE2, b);
                    }
            }
            out.insert(out.end(), tag.body - (tag.total - tag.length), tag.body + tag.length);
            continue;
        }
        Place place;
        if (!ParsePlace(tag, &place))
            return false;
        Place original = place;
        if (IsRowDepth(place.depth)) {
            if (place.flags & PLACE_NAME)
                ++rows_seen;
            if (place.flags & PLACE_MATRIX)
                place.matrix.ty += RowShift(place.depth);
        } else if (place.depth == HEADER_DEPTH && (place.flags & PLACE_MATRIX)) {
            place.matrix.ty -= Twips((11 * NEW_GAP - (LAST_Y - FIRST_Y)) / 2);
            header_seen = 1;
        } else if (place.depth == PANEL_DEPTH && (place.flags & PLACE_MATRIX)) {
            Stretch(place.matrix);
            panel_seen = 1;
        }
        WriteTag(out, TAG_PLACE2, BuildPlace(place));

        // our rows are copies of these two (as option rows instead of sliders)
        for (int n = 0; n < 2; ++n) {
            if (original.depth != TIMING_FROM[n])
                continue;
            Place copy = original;
            copy.depth = NEW_DEPTH[n];
            if (copy.flags & PLACE_CHAR)
                copy.character = OPTION_ROW;
            if (copy.flags & PLACE_NAME)
                copy.name = NEW_NAME[n];
            if (copy.flags & PLACE_MATRIX) {
                int row_index = n == 0 ? 1 : 2;   // screen position
                const Row &from = n == 0 ? ROWS[1] : ROWS[2];
                copy.matrix.ty += Twips(NewY(row_index) - from.final_y);
            }
            WriteTag(out, TAG_PLACE2, BuildPlace(copy));
        }
    }
    return rows_seen >= 10 && header_seen && panel_seen;
}

// The panel behind the Gameplay rows (sprite 101, "backing") has two frames,
// NoStereo (5 rows) and Stereo (8 rows, the 3D settings). SixRows goes a third
// of the way from one to the other. The Social screen uses this sprite too,
// so the old frames stay as they are.

const uint16_t BACKING_SPRITE = 101;
const uint16_t BACKING_FILL_DEPTH = 9;
const uint16_t BACKING_FILL_FIVE = 90;    // fill shape of the 5-row panel
const double FILL_TOP = -52.9, FILL_BOTTOM_FIVE = 165.45, FILL_BOTTOM_EIGHT = 281.0;
const uint16_t TAG_FRAME_LABEL = 43, TAG_END = 0;

int32_t Between(int32_t a, int32_t b, double t) { return static_cast<int32_t>(lround(a + (b - a) * t)); }

bool AddSixRowFrame(const uint8_t *body, uint32_t length, std::vector<uint8_t> &out)
{
    if (length < 4 || (body[2] | (body[3] << 8)) != 2)
        return false;
    // where each piece is at the end of NoStereo and Stereo
    struct Piece {
        uint16_t depth;
        Matrix five, eight;
        bool in_five = false, in_eight = false;
    };
    std::vector<Piece> pieces;
    auto find = [&](uint16_t depth) -> Piece & {
        for (Piece &p : pieces)
            if (p.depth == depth)
                return p;
        pieces.push_back(Piece());
        pieces.back().depth = depth;
        return pieces.back();
    };
    const uint8_t *p = body + 4, *end = body + length, *end_tag = nullptr;
    int frame = 0;
    bool labels_ok = false;
    Tag tag;
    while (p < end && ReadTag(p, end, &tag)) {
        if (tag.code == TAG_END) {
            end_tag = p;
            break;
        }
        if (tag.code == TAG_SHOW_FRAME)
            ++frame;
        else if (tag.code == TAG_FRAME_LABEL && frame == 1 && tag.length >= 6 && memcmp(tag.body, "Stereo", 6) == 0)
            labels_ok = true;
        else if (tag.code == TAG_PLACE3)
            return false;
        else if (tag.code == TAG_PLACE2) {
            Place place;
            if (!ParsePlace(tag, &place))
                return false;
            if (place.flags & PLACE_MATRIX) {
                Piece &piece = find(place.depth);
                if (frame == 0) {
                    piece.five = place.matrix;
                    piece.in_five = true;
                    piece.eight = place.matrix;
                } else {
                    piece.eight = place.matrix;
                    piece.in_eight = true;
                }
            }
        }
        p += tag.total;
    }
    if (!labels_ok || !end_tag || frame != 2)
        return false;

    out.assign(body, end_tag);
    out[2] = 3;   // frame count
    out[3] = 0;
    std::vector<uint8_t> label(std::begin("SixRows"), std::end("SixRows"));
    WriteTag(out, TAG_FRAME_LABEL, label);
    const double t = 1.0 / 3.0;
    for (const Piece &piece : pieces) {
        if (!piece.in_five)
            continue;
        Place place;
        place.depth = piece.depth;
        place.character = 0;
        if (piece.depth == BACKING_FILL_DEPTH) {
            // the 8 row frame has a different fill shape, so stretch the 5 row one
            std::vector<uint8_t> remove = {static_cast<uint8_t>(piece.depth), 0};
            WriteTag(out, TAG_REMOVE2, remove);
            double bottom = FILL_BOTTOM_FIVE + (FILL_BOTTOM_EIGHT - FILL_BOTTOM_FIVE) * t;
            double k = (bottom - FILL_TOP) / (FILL_BOTTOM_FIVE - FILL_TOP);
            place.flags = PLACE_CHAR | PLACE_MATRIX;
            place.character = BACKING_FILL_FIVE;
            place.matrix = piece.five;
            place.matrix.scale = true;
            place.matrix.sy = static_cast<int32_t>(lround(piece.five.sy * k));
            place.matrix.ty = piece.five.ty + Twips(FILL_TOP * (1 - k));
        } else {
            place.flags = PLACE_MOVE | PLACE_MATRIX;
            const Matrix &a = piece.five, &b = piece.eight;
            place.matrix = a;
            place.matrix.scale = a.scale || b.scale;
            place.matrix.rotate = a.rotate || b.rotate;
            place.matrix.sx = Between(a.sx, b.sx, t);
            place.matrix.sy = Between(a.sy, b.sy, t);
            place.matrix.r0 = Between(a.r0, b.r0, t);
            place.matrix.r1 = Between(a.r1, b.r1, t);
            place.matrix.tx = Between(a.tx, b.tx, t);
            place.matrix.ty = Between(a.ty, b.ty, t);
        }
        WriteTag(out, TAG_PLACE2, BuildPlace(place));
    }
    WriteTag(out, TAG_SHOW_FRAME, {});
    WriteTag(out, TAG_END, {});
    return true;
}

// Pause menu rows (mc_option_1 to 8) are in sprite 111, its 4th frame is the
// 8 row layout Practice uses. mc_option_9 goes one row under mc_option_8.

const char *PAUSE_LAST_ROW = "mc_option_8";
const char *PAUSE_NEW_ROW = "mc_option_9";
const uint16_t PAUSE_NEW_DEPTH = 104;   // rows are at depths 8, 20, ... 92
const double PAUSE_ROW_GAP = 42.0;

bool AddPauseRowNine(const uint8_t *body, uint32_t length, std::vector<uint8_t> &out)
{
    out.assign(body, body + 4);
    const uint8_t *p = body + 4, *end = body + length;
    bool added = false;
    Tag tag;
    while (p < end && ReadTag(p, end, &tag)) {
        out.insert(out.end(), p, p + tag.total);
        p += tag.total;
        if (tag.code == TAG_PLACE3)
            return false;
        if (tag.code != TAG_PLACE2 || added)
            continue;
        Place place;
        if (!ParsePlace(tag, &place))
            return false;
        if ((place.flags & PLACE_NAME) && place.name == PAUSE_LAST_ROW && (place.flags & PLACE_MATRIX) &&
            (place.flags & PLACE_CHAR)) {
            place.depth = PAUSE_NEW_DEPTH;
            place.name = PAUSE_NEW_ROW;
            place.matrix.ty += Twips(PAUSE_ROW_GAP);
            WriteTag(out, TAG_PLACE2, BuildPlace(place));
            added = true;
        }
    }
    return added;
}

bool IsPauseRowSprite(const uint8_t *body, uint32_t length)
{
    static const char needle[] = "mc_option_8";
    return std::search(body, body + length, needle, needle + sizeof(needle)) != body + length &&
           std::search(body, body + length, PAUSE_NEW_ROW, PAUSE_NEW_ROW + strlen(PAUSE_NEW_ROW) + 1) ==
               body + length;
}

}  // namespace

bool video_rows_added = false;
bool six_row_panel_added = false;
bool pause_row_nine_added = false;

bool PatchPauseMovie(const uint8_t *data, size_t size, std::vector<uint8_t> &out)
{
    if (size < 32 || memcmp(data, "GFX", 3) != 0)
        return false;
    uint32_t file_length = data[4] | (data[5] << 8) | (data[6] << 16) | (static_cast<uint32_t>(data[7]) << 24);
    if (file_length > size)
        return false;
    int nbits = data[8] >> 3;
    size_t header = 8 + ((5 + 4 * nbits + 7) / 8) + 4;
    const uint8_t *p = data + header, *end = data + file_length;
    out.assign(data, data + header);
    bool patched = false;
    Tag tag;
    while (p < end && ReadTag(p, end, &tag)) {
        std::vector<uint8_t> sprite;
        if (!patched && tag.code == TAG_SPRITE && IsPauseRowSprite(tag.body, tag.length) &&
            AddPauseRowNine(tag.body, tag.length, sprite)) {
            WriteTag(out, TAG_SPRITE, sprite, true);
            patched = true;
        } else {
            out.insert(out.end(), p, p + tag.total);
        }
        p += tag.total;
    }
    if (!patched)
        return false;
    uint32_t new_length = static_cast<uint32_t>(out.size());
    for (int i = 0; i < 4; ++i)
        out[4 + i] = static_cast<uint8_t>((new_length >> (8 * i)) & 0xFF);
    pause_row_nine_added = true;
    return true;
}

bool PatchOptionsMovie(const uint8_t *data, size_t size, std::vector<uint8_t> &out)
{
    // "GFX", version, file length, frame size (RECT), frame rate, frame count
    if (size < 32 || memcmp(data, "GFX", 3) != 0)
        return false;
    uint32_t file_length = data[4] | (data[5] << 8) | (data[6] << 16) | (static_cast<uint32_t>(data[7]) << 24);
    if (file_length > size)
        return false;
    int nbits = data[8] >> 3;
    size_t header = 8 + ((5 + 4 * nbits + 7) / 8) + 4;
    const uint8_t *p = data + header, *end = data + file_length;

    // is it the options movie at all
    bool found = false;
    Tag tag;
    for (const uint8_t *q = p; q < end && ReadTag(q, end, &tag); q += tag.total)
        if (tag.code == TAG_SPRITE && tag.length >= 2 && (tag.body[0] | (tag.body[1] << 8)) == VIDEO_SPRITE) {
            found = true;
            break;
        }
    if (!found)
        return false;

    out.assign(data, data + header);
    while (p < end && ReadTag(p, end, &tag)) {
        if (tag.code == TAG_SPRITE && tag.length >= 2 && (tag.body[0] | (tag.body[1] << 8)) == VIDEO_SPRITE) {
            std::vector<uint8_t> sprite;
            if (!RewriteVideoSprite(tag.body, tag.length, sprite))
                return false;
            WriteTag(out, TAG_SPRITE, sprite, true);
        } else if (tag.code == TAG_SPRITE && tag.length >= 2 && (tag.body[0] | (tag.body[1] << 8)) == BACKING_SPRITE) {
            std::vector<uint8_t> sprite;
            if (AddSixRowFrame(tag.body, tag.length, sprite)) {
                WriteTag(out, TAG_SPRITE, sprite, true);
                six_row_panel_added = true;
            } else {
                out.insert(out.end(), p, p + tag.total);
            }
        } else {
            out.insert(out.end(), p, p + tag.total);
        }
        p += tag.total;
    }
    uint32_t new_length = static_cast<uint32_t>(out.size());
    for (int i = 0; i < 4; ++i)
        out[4 + i] = static_cast<uint8_t>((new_length >> (8 * i)) & 0xFF);
    video_rows_added = true;
    return true;
}

}  // namespace swf_patch
