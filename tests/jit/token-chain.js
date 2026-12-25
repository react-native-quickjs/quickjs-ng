// one token compared with a chain of strings, through a getter: the parser of an assembler
class Tok {
    constructor(at, s) { this._at = at; this._string = s; }
    isEqualTo(o) {
        if (o instanceof Tok) return this.string === o.string;
        return this.string === o;
    }
    get string() { return this._string; }
    get at() { return this._at; }
}
const isInt = t => /^[0-9]/.test(t.string), isStr = t => /^".*"/.test(t.string);
class P {
    constructor(text) {
        this.tokens = [];
        this.idx = 0;
        while (text.length) {
            const m = text.match(/^[a-z]+|^[0-9]+|^[-~+(){}]|^ +/);
            text = text.slice(m[0].length);
            if (m[0] !== ' ') this.tokens.push(new Tok(this.tokens.length, m[0]));
        }
        this.tokens.push(new Tok(this.tokens.length, '}'));
    }
    could() {
        return this.tokens[this.idx].isEqualTo("-") || this.tokens[this.idx].isEqualTo("~") || this.tokens[this.idx].isEqualTo("constexpr") ||
            this.tokens[this.idx].isEqualTo("sizeof") || isInt(this.tokens[this.idx]) || isStr(this.tokens[this.idx]) || this.tokens[this.idx].isEqualTo("(");
    }
    run() {
        let s = '', n = 0;
        while (!this.tokens[this.idx].isEqualTo("}")) {
            if (this.tokens[this.idx].isEqualTo("constexpr")) { s += 'C'; this.idx++; }
            else if (this.could()) { s += 'e'; this.idx++; }
            else if (this.tokens[this.idx].isEqualTo("if")) { s += 'i'; this.idx++; }
            else if (this.tokens[this.idx].isEqualTo("macro")) { s += 'm'; this.idx++; }
            else if (this.tokens[this.idx].isEqualTo(this.tokens[0])) { s += '0'; this.idx++; }
            else { s += '.'; this.idx++; }
            n++;
        }
        return s + n;
    }
}
const texts = ['first if constexpr - 12 macro ~ ( sizeof abc if 7 first', 'if if if x', 'constexpr', 'x y sizeof constexpr constexpr - - 1', 'macro macro if ~ first'];
let h = 0, last = '';
for (let i = 0; i < 6000; i++) {
    const r = new P(texts[i % texts.length]).run();
    for (let k = 0; k < r.length; k++) h = (h * 31 + r.charCodeAt(k)) | 0;
    if (i >= 5995) last += r + ' ';
}
print(h, last);
