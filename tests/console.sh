#!/bin/sh
# console.sh QJS: the parts of the shell that are bytecode in the program: the console, and `qjs -c`, which makes a program of a file
q=$1; d=$(mktemp -d "${TMPDIR:-/tmp}/console.XXXXXX") || exit 2; bad=0
is() { # WHAT WANTED OUTPUT
    case $3 in *"$2"*) ;; *) echo "FAIL $1: \"$2\" is not in: $3"; bad=1;; esac
}
is "the console" 1764 "$(echo '42 * 42' | "$q" -i 2>&1)"
echo 'import * as os from "qjs:os"; os.signal(os.SIGTERM, () => 0); os.signal(os.SIGTERM, null); console.log("signal set")' > "$d/g.js"
is "a signal handler" "signal set" "$("$q" "$d/g.js" 2>&1)"
echo 'console.log("made", [1, 2, 3].map((x) => x * 14).join())' > "$d/a.js"
"$q" -c "$d/a.js" -o "$d/a.exe" || bad=1
is "a program made of a file" "made 14,28,42" "$("$d/a.exe" 2>&1)"
# a file is a module if it parses as one, and else a script
echo 'console.log("module", this === undefined, typeof import.meta)' > "$d/m.js"
is "a module" "module true object" "$("$q" "$d/m.js" 2>&1)"
echo 'with ({ a: 7 }) console.log("script", a, this === globalThis)' > "$d/s.js"
is "a script" "script 7 true" "$("$q" "$d/s.js" 2>&1)"
echo 'import { x } from "./missing.js"; with (x);' > "$d/n.js"
is "an error in both" "SyntaxError" "$("$q" "$d/n.js" 2>&1)"
echo 'import { x } from "./missing.js"; console.log(x)' > "$d/i.js"
is "a module that is missing" "missing.js" "$("$q" "$d/i.js" 2>&1)"
echo 'var a = ;' > "$d/e.js"; echo 'import "./e.js"' > "$d/j.js"
is "an error in an import" "e.js:1" "$("$q" "$d/j.js" 2>&1)"
rm -r "$d"
[ $bad = 0 ] && echo "console: ok"
exit $bad
