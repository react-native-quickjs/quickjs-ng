// What the try block came to is no result of a statement whose catch block has none.
import { assert } from "./assert.js";

const ev = (s) => (0, eval)(s);

assert(ev("1; try { 2; throw 0; } catch (e) { }"), undefined);
assert(ev("1; try { 2; throw 0; } catch { 3; }"), 3);
assert(ev("1; try { 2; } catch (e) { 3; }"), 2);
assert(ev("1; try { 2; throw 0; } catch (e) { } finally { 4; }"), undefined);
assert(ev("do { 1; try { 2; throw 0; } catch (e) { break; } } while (0)"), undefined);
assert(ev("try { 1; if (true) { 2; throw ''; } } catch ({ length }) { length; }"), 0);
