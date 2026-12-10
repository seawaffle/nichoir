// A patch as text: the tree, one line each for a chain's source, a unit, a parameter and a pin, indented by depth.
//
//     NICHOIR 1
//     UNIT OSC
//      PARAM PITCH 0.0000 12.0000        bias, gain
//       SOURCE PITCH                     the parameter's sub-chain: its source, then its units
//       PIN 0                            the parameter is pinned to knob A of the performance page
//
// Units and parameters are stored by name: a unit this version does not have is left out with everything under it,
// and so is a parameter.
#include "engine.hpp"

#include <enaga/string.h>

namespace nichoir {
namespace {

struct Writer {
    char *out;
    uint32_t size, n = 0;
    bool full = false;

    void put(char c) {
        if (n < size) out[n++] = c;
        else full = true;
    }
    void text(const char *s) { while (*s) put(*s++); }
    void indent(int depth) { for (int i = 0; i < depth; i++) put(' '); }
    void number(float v) {                    // four decimals
        if (v < 0) { put('-'); v = -v; }
        uint32_t whole = uint32_t(v), fraction = uint32_t((v - float(whole)) * 10000.0f + 0.5f);
        if (fraction >= 10000) { whole++; fraction -= 10000; }
        char digits[12];
        int k = 0;
        do { digits[k++] = char('0' + whole % 10); whole /= 10; } while (whole);
        while (k) put(digits[--k]);
        put('.');
        for (uint32_t scale = 1000; scale; scale /= 10) put(char('0' + fraction / scale % 10));
    }
};

void write_chain(Writer &w, const Engine &engine, const Chain &chain, int depth) {
    if (chain.source != kSourceNone) {
        w.indent(depth);
        w.text("SOURCE ");
        w.text(source_token(chain.source));
        w.put('\n');
    }
    for (int i = 0; i < chain.count; i++) {
        const Unit *u = chain.units[i];
        w.indent(depth);
        w.text("UNIT ");
        w.text(u->type->name);
        w.put('\n');
        for (int k = 0; k < u->type->param_count; k++) {
            w.indent(depth + 1);
            w.text("PARAM ");
            w.text(u->type->params[k].name);
            w.put(' ');
            w.number(u->bias[k]);
            w.put(' ');
            w.number(u->gain[k]);
            w.put('\n');
            int pin = engine.pin_of(u, k);
            if (pin >= 0) {
                w.indent(depth + 2);
                w.text("PIN ");
                w.put(char('0' + pin));
                w.put('\n');
            }
            write_chain(w, engine, u->sub[k], depth + 2);
        }
    }
}

// Reads the text a line at a time: `depth` is the current line's indent and word() takes its words in turn.
struct Reader {
    const char *at, *end;
    int depth = 0;
    bool more = false;                        // a line is waiting

    void next_line() {
        for (;;) {
            if (at >= end) { more = false; return; }
            depth = 0;
            while (at < end && *at == ' ') { at++; depth++; }
            if (at < end && *at != '\n' && *at != '\r') { more = true; return; }
            while (at < end && *at != '\n') at++;      // an empty line
            if (at < end) at++;
        }
    }
    void skip_line() {
        while (at < end && *at != '\n') at++;
        if (at < end) at++;
        next_line();
    }
    // The line's next word into out (cut to fit); false at the line's end.
    bool word(char *out, int size) {
        while (at < end && *at == ' ') at++;
        int n = 0;
        while (at < end && *at != ' ' && *at != '\n' && *at != '\r') {
            if (n < size - 1) out[n++] = *at;
            at++;
        }
        out[n] = 0;
        return n > 0;
    }
    float number() {
        char text[24];
        if (!word(text, sizeof text)) return 0.0f;
        const char *s = text;
        bool negative = *s == '-';
        if (negative) s++;
        float v = 0.0f, scale = 1.0f;
        for (; *s >= '0' && *s <= '9'; s++) v = v * 10.0f + float(*s - '0');
        if (*s == '.') for (s++; *s >= '0' && *s <= '9'; s++) { scale *= 0.1f; v += float(*s - '0') * scale; }
        return negative ? -v : v;
    }
    void skip_deeper(int than) { while (more && depth > than) skip_line(); }
};

int find_source(const char *token) {
    for (int i = 0; i < kSourceCount; i++) if (strcmp(source_token(i), token) == 0) return i;
    return kSourceNone;
}

float clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

// The lines at `depth` are the chain's: SOURCE, PIN (for the parameter the chain belongs to) and UNIT, each unit
// followed by its PARAM lines one deeper and their chains two deeper.
void read_chain(Reader &r, Engine &engine, Chain &chain, int depth) {
    char word[24];
    chain.source = kSourceNone;               // a new unit's default source stands only for a new unit
    while (r.more && r.depth == depth) {
        r.word(word, sizeof word);
        if (strcmp(word, "SOURCE") == 0) {
            r.word(word, sizeof word);
            chain.source = uint8_t(find_source(word));
            r.skip_line();
        } else if (strcmp(word, "PIN") == 0) {
            int slot = int(r.number());
            if (chain.owner && slot >= 0 && slot < kPins) engine.pin(slot) = {chain.owner, chain.owner_param};
            r.skip_line();
        } else if (strcmp(word, "UNIT") == 0) {
            r.word(word, sizeof word);
            r.skip_line();
            const UnitType *type = find_type(word);
            Unit *u = type ? engine.insert(chain, chain.count, type) : nullptr;
            if (!u) { r.skip_deeper(depth); continue; }
            for (int k = 0; k < type->param_count; k++) u->sub[k].source = kSourceNone;
            while (r.more && r.depth == depth + 1) {
                r.word(word, sizeof word);
                int k = -1;
                if (strcmp(word, "PARAM") == 0 && r.word(word, sizeof word)) {
                    for (int i = 0; i < type->param_count; i++) if (strcmp(type->params[i].name, word) == 0) k = i;
                }
                if (k < 0) { r.skip_line(); r.skip_deeper(depth + 1); continue; }
                u->bias[k] = clamp(r.number(), type->params[k].min, type->params[k].max);
                u->gain[k] = r.number();
                r.skip_line();
                read_chain(r, engine, u->sub[k], depth + 2);
            }
            r.skip_deeper(depth);
        } else {
            r.skip_line();
            r.skip_deeper(depth);
        }
    }
    r.skip_deeper(depth);
}

}  // namespace

uint32_t Engine::save(char *out, uint32_t size) const {
    Writer w{out, size};
    w.text("NICHOIR 1\n");
    write_chain(w, *this, root_, 0);
    return w.full ? 0 : w.n;
}

bool Engine::load(const char *text, uint32_t bytes) {
    clear();
    Reader r{text, text + bytes};
    r.next_line();
    char word[24];
    bool ok = r.more && r.depth == 0 && r.word(word, sizeof word) && strcmp(word, "NICHOIR") == 0;
    if (ok) {
        r.skip_line();
        read_chain(r, *this, root_, 0);
    }
    commit();
    return ok;
}

}  // namespace nichoir
