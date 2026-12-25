// Code is left inside functions built into each other, the inner one with a handler. It finishes in the interpreter, and then one of those around it throws: what
// their registers hold is released once. Fails with QJS_JIT_SYNC=1 QJS_JIT_EXIT_EVERY=6 QJS_JIT_TICK=1 where it is released twice.
class SyntaxFault extends Error {}

function make() {
    let tokens = [], at = 0;
    function peek() { return at < tokens.length ? tokens[at] : null; }
    function next() { return at < tokens.length ? tokens[at++] : null; }
    function test(...texts) { let t = peek(); return t && texts.includes(t) ? t : null; }
    function tryConsume(...texts) { let r = test(...texts); if (r) next(); return r; }
    function consume(...texts) {
        let t = next();
        if (!t || !texts.includes(t)) throw new SyntaxFault("Unexpected " + t + "; expected: " + texts);
        return t;
    }
    function testScope(callback) {
        let state = at;
        try { callback(); return true; }
        catch (e) { if (e instanceof SyntaxFault) return false; throw e; }
        finally { at = state; }
    }
    function isCall() { return testScope(() => { consume("f", "g"); consume("("); }); }
    function parseCall() { let name = consume("f", "g"); consume("("); let args = []; while (!test(")")) { args.push(parse()); if (!tryConsume(",")) break; } consume(")"); return [name, args]; }
    function parseTerm() {
        let t = next();
        if (t === null) throw new SyntaxFault("end");
        if (t === "(") { let r = parse(); consume(")"); return r; }
        if (t >= "a" && t <= "z") return t;
        throw new SyntaxFault("term " + t);
    }
    function suffix(left, accepted) {
        let t;
        while ((t = tryConsume(...accepted))) {
            switch (t) {
            case "++": case "--": return [left, t];
            case ".": case "->": left = [left, t, next()]; break;
            case "[": left = [left, parse()]; consume("]"); break;
            }
        }
        return left;
    }
    function parsePossibleSuffix() {
        let accepted = ["++", "--", ".", "->", "["];
        let limited = [".", "->", "["];
        let left;
        if (isCall()) {
            left = parseCall();
            accepted = limited;
        } else
            left = parseTerm();
        return suffix(left, accepted);
    }
    function parsePrefix() {
        if (test("++", "--")) return [next(), parsePrefix()];
        let t;
        if ((t = tryConsume("+", "-", "~"))) return [t, parsePrefix()];
        if ((t = tryConsume("*"))) return [t, parsePrefix()];
        return parsePossibleSuffix();
    }
    function parse() { let left = parsePrefix(), t; while ((t = tryConsume("*", "+", "-"))) left = [left, t, parsePrefix()]; return left; }
    return text => {
        tokens = text.split(" ");
        at = 0;
        try { let r = parse(); return JSON.stringify(r).length + at; }
        catch (e) { if (!(e instanceof SyntaxFault)) throw e; return -at; }
    };
}

const texts = ["a + b", "f ( a , b . c ) . d", "a [ b ] ++", "( a", "a . b [ f ( a", "f ( a ) [ b -> c ] + - g ( ( a ) )", "( f ( ) ) --", "* a -> b [ 1", "~ ( ( ( a . b", "g ( * a , ++ b ) -> z [ q ]"];
let sum = 0, want;
const run = make();
for (let i = 0; i < 6000; i++) {
    let s = 0;
    for (const t of texts) s += run(t);
    if (want === undefined) want = s;
    else if (s !== want) throw new Error(i + ": " + s + " instead of " + want);
    sum += s;
}
print("ok " + sum);
