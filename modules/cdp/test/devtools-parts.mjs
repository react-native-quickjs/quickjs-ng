// Copyright (c) Ammar Ahmed. MIT license, see LICENSE.
//
// What devtools-test.mjs does with DevTools. Each part begins with a new program and a new DevTools, and says what the panels show.

const sleep = ms => new Promise(r => setTimeout(r, ms));
const byText = (selector, text) => `T.all(${JSON.stringify(selector)}).filter(T.shown).find(e => T.text(e) === ${JSON.stringify(text)})`;
// The key opens the drawer when there is no list of completions.
const closeList = async d => { if (await d.see(`T.all(".cm-tooltip-autocomplete").length > 0`)) await d.key("Escape"); };
const messages = d => d.see(`T.all(".console-message-wrapper").map(T.text).join("\\n--\\n")`);
const count = d => d.see(`T.all(".console-message-wrapper").length`);

// The console keeps in the page only what can be seen, so that each run begins with an empty one.
async function run(d, text) {
    await d.key("l", 2);
    await d.until(`T.all(".console-message-wrapper").length <= 1`, 2000).catch(() => {});
    const before = await count(d);
    await d.type(text);
    await closeList(d);
    await d.key("Enter");
    await d.until(`T.all(".console-message-wrapper").length >= ${before + 2}`, 3000).catch(() => {});
    await new Promise(r => setTimeout(r, 250));
    return d.see(`T.all(".console-message-wrapper").slice(${before}).map(T.text).join("\\n")`);
}

const openProgram = (d, line) => d.see(`(async () => {
    const { Workspace } = await T.module("models/workspace/workspace.js"), { Revealer } = await T.module("core/common/common.js");
    let code;
    for (let i = 0; i < 50 && !code; i++, await new Promise(r => setTimeout(r, 100)))
        code = Workspace.WorkspaceImpl.instance().uiSourceCodes().find(u => u.url().endsWith("devtools-program.mjs"));
    globalThis.code = code;
    await Revealer.reveal(code.uiLocation(${line - 1}, 0));
    return code.url();
})()`);

const lines = (text, keep, change = l => l) => text.split("\n").filter(l => l.startsWith("## ") || l.startsWith("FAILED") || keep(l)).map(change).join("\n");
const without = (text, ...known) => lines(text, l => !known.some(k => k.test(l)));

// What is compared of a part: its text without the differences that README.md gives a reason for, and without sizes, times and numbers of objects.
export const compared = {
    // node's console prints as well, and its own code reports the rejection; the engines name the time zone differently
    console: t => without(t, /^VM:1$/, /^[┌│├└]/, /^one$/, /^Assertion failed: not the same$/, /^(default|x): 1$/, /^Trace: here$/, /^ +at <anonymous>:1:\d+$/,
        /^node:internal/, /RangeError: nobody$/, /GMT\+?-?\d* ?/),
    completion: t => without(t, /^Performance/),
    sources: t => without(t, /^(set)?Timeout$/),
    scopes: t => without(t, /^(Rich|busyCalls|catching|leak|loadWasm|outer|waiting|wasmCalls) : /),
    performance: t => lines(t, l => /busy|anonymous/.test(l), l => l.replace(/^[\d.]+ [\d.]+ /, "")).split("\n").filter((l, i, all) => all.indexOf(l) === i).sort().join("\n"),
    memory: t => lines(t, l => /^(Leaked|\[\d+\]inArray|keptinglobal)/.test(l), l => l.replace(/(@\d+| \/).*/, "").replace(/^\[\d+\]/, "[n]").replace(/^(Leaked×\d+) .*/, "$1").replace(/ \| [\d.]+ kB.*/, "")),
    allocations: t => lines(t, l => /leak/i.test(l), l => l.replace(/^.* kB?[\d.]* ?%? \| (?=[lL]eak)/, "").replace(/^.*% \| (?=[lL]eak)/, "").replace(/^(Leaked×[\d,]+) .*/, "$1")),
    // node 24 takes the edit and newer versions of V8 refuse it: the code that runs has to be the one that the answer speaks of
    edit: t => /^status: Ok$/m.test(t) && /^'edited sum 6'$/m.test(t) || /^refused: ./m.test(t) && /^'sum 6'$/m.test(t) ? "" : t,
    // the names of node's own objects among the completions, and its frames above the program's
    frames: t => without(t, /^(set)?Timeout$/, /^    at (Timeout\._onTimeout \()?<anonymous>:1:18\)?$/, /^(ReadableStream|Performance)/).replace(/,\["listOnTimeout.*(?=\])/, "")
        .replace(" listOnTimeout processTimers", "").replace(/(?<=## completion in outer\nmoved\n)[^]*?(?=\n## )/, ""),
    objects: t => without(t, /^immutable: false$/, /^(columnNumber|fileName|lineNumber): /, /^\d+: (Module|Global) \{/, /^\[\[ArrayBufferData\]\]: /),
    maps: t => without(t, /^(set)?Timeout$/),
    // the name of a module is made in another way by the V8 of node 24
    wasm: t => without(t, /^(set)?Timeout$/, /^[\d.,]+ ms.* (\(|wasmCalls|twice|imported|wasm-to-js|js-to-wasm)/).replace(/\b[0-9a-f]{7,8}(?=:|$)/gm, "MODULE").replace(/^[\d.,]+ ms.* \| spin/m, "spin"),
    coverage: t => lines(t, l => /program/i.test(l)),
    // node's own frames are ignored too, which DevTools says
    ignored: t => without(t, /^(set)?Timeout$/, /^Show ignore-listed frames$/),
};

export default {
    async console(d, say) {
        say("at the start", await messages(d));
        await d.view("console");
        for (const text of ["1 + 2", "'text'", "-0", "10n ** 20n", "Symbol('s')", "[1, 2, , 4]", "({a: 1, b: {c: [1, 2]}, 'd-e': null})", "outer(4)",
            "new Map([[{k: 1}, 'v']])", "new Set([1, 'two'])", "new Date(0)", "/a+/gi", "new Point(1, 2)", "Point", "outer", "x => x * 2",
            "Promise.resolve(5)", "Promise.reject(new Error('no')).catch(() => {}), 1", "new Uint8Array([1, 2, 3])", "new Proxy({a: 1}, {})", "new Error('made')", "throwing()",
            "undefinedName", "let once = 5", "once", "let once = 6", "await waiting(21)", "class A extends Point {}; new A(5, 6)", "globalThis.nothing", "'a\\nb'",
            "console.log('%cstyled %s %d %o', 'color: red', 'text', 42, {a: 1})", "console.error('bad', new TypeError('t'))", "console.warn('careful')",
            "console.table([{a: 1, b: 'x'}, {a: 2, b: 'y'}])", "console.group('one'); console.log('in it'); console.groupCollapsed('two'); console.log('hidden'); console.groupEnd(); console.groupEnd()",
            "console.assert(1 === 2, 'not the same')", "console.count(); console.count('x')", "console.trace('here')", "console.dir({deep: {er: 1}})", "$_", "function (", "copy", "keys({a: 1, b: 2})", "queryObjects(Point)", "throw {code: 1}", "Object.create(null)", "new (class Foo { #p = 1; get g() { return 1; } static s = 2 })",
            "new WeakMap([[Point, 1]])", "[1,2,3].entries()", "(function* () { yield 1 })()", "new Array(1000).fill(7)", "'long '.repeat(200).length", "new ArrayBuffer(8)", "Object.assign(() => {}, {p: 1})", "Promise.reject(new RangeError('nobody'))"])
            say("> " + text, await run(d, text));
    },
    async completion(d, say) {
        await d.view("console");
        for (const text of ["Poi", "[1, 2].fi", "kept.fi", "Math.hy"]) {
            await d.type(text);
            await d.until(`T.all(".cm-tooltip-autocomplete").length > 0`, 3000).catch(() => {});
            say(text, await d.see(`T.all(".cm-tooltip-autocomplete li").slice(0, 12).map(T.text).join("\\n")`));
            await closeList(d);
            await d.key("a", 2);
            await d.key("Backspace");
        }
        await d.type("busyLoop(5) + 1");
        await new Promise(r => setTimeout(r, 800));
        say("result before Enter", await d.see(`T.all(".console-eager-preview").map(T.text).join("\\n")`));
    },
    async sources(d, say) {
        await openProgram(d, 1);
        await sleep(1000);
        say("scripts", await d.text(".navigator-file-tree-item"));
        const paused = () => d.until(`T.all(".call-frame-item").length > 0`).then(() => sleep(700));
        const running = () => d.until(`T.all(".call-frame-item").filter(T.shown).length === 0`);
        const state = async title => say(title, await d.see(`[".paused-message", ".cm-executionLine", ".call-frame-item, .async-header", ".scope-chain-sidebar-pane-section", ".cm-variableValues"]
            .map(s => T.all(s).filter(T.shown).map(T.text).join("\\n")).join("\\n-\\n")`));
        const set = (line, condition = "", log = false) => d.see(`(async () => {
            const { BreakpointManager } = await T.module("models/breakpoints/breakpoints.js");
            const b = await BreakpointManager.BreakpointManager.instance().setBreakpoint(code, ${line - 1}, 0, ${JSON.stringify(condition)}, true, ${log}, "USER_ACTION");
            (globalThis.points ??= []).push(b);
        })()`);
        const clear = () => d.see(`(async () => { for (const b of globalThis.points ?? []) await b.remove(false); globalThis.points = []; })()`);

        await set(17);
        await d.inProgram("setTimeout(() => outer(4), 0)");
        await paused(); await state("breakpoint");
        say("breakpoints", await d.text(".breakpoint-item"));
        for (const [name, action] of [["over", "debugger.step-over"], ["out", "debugger.step-out"], ["into", "debugger.step-into"]]) {
            await d.act(action); await sleep(300); await paused(); await state("step " + name);
        }
        await d.act("debugger.toggle-pause"); await running(); await clear();

        await set(15, "i === 2");
        await d.inProgram("setTimeout(() => outer(4), 0)");
        await paused(); await state("condition");
        await d.act("debugger.toggle-pause"); await running(); await clear();

        await set(36);
        await d.inProgram("waiting(21)");
        await paused(); await state("async");
        await d.act("debugger.toggle-pause"); await running(); await clear();

        // a variable and a watch
        await set(17);
        await d.inProgram("setTimeout(() => outer(4).at(-1), 0)");
        await paused();
        say("set variable", await d.see(`(async () => {
            const { DebuggerModel, TargetManager } = await T.module("core/sdk/sdk.js");
            const frame = TargetManager.TargetManager.instance().rootTarget().model(DebuggerModel.DebuggerModel).debuggerPausedDetails().callFrames[0];
            const r = await frame.setVariableValue?.(0, "sum", { value: 100 }) ?? await frame.debuggerModel.agent.invoke_setVariableValue({ scopeNumber: 0, variableName: "sum", newValue: { value: 100 }, callFrameId: frame.id });
            return JSON.stringify(r) ?? "done";
        })()`));
        await d.see(`T.module("panels/sources/sources.js").then(m => m.WatchExpressionsSidebarPane.WatchExpressionsSidebarPane.instance())`).catch(() => {});
        await d.act("debugger.step-over"); await sleep(300); await paused(); await state("after the change");
        await d.act("debugger.toggle-pause"); await running(); await clear();

        await d.view("console");
        await set(15, '"i is", i', true);
        await run(d, "outer(2) && 1");
        say("logpoint", await messages(d));
        await clear();

        for (const [title, uncaught, caught, call] of [["caught", true, true, "catching()"], ["uncaught", true, false, "catching(); throwing()"]]) {
            await d.see(`T.module("core/common/common.js").then(({ Settings }) => { const s = Settings.Settings.instance();
                s.moduleSetting("pause-on-uncaught-exception").set(${uncaught}); s.moduleSetting("pause-on-caught-exception").set(${caught}); })`);
            await sleep(300);
            // a page's exception that nobody catches would end node, so that a promise's is taken
            await d.inProgram(`setTimeout(async () => { ${call} }, 0)`);
            await paused(); await state("exception, " + title);
            await d.act("debugger.toggle-pause"); await sleep(700);
            say("goes on", await d.text(".paused-message"));
        }
    },
    async scopes(d, say) {
        // the pane reads them when it is made
        await d.see(`T.module("core/common/common.js").then(({ Settings }) => { Settings.Settings.instance().createLocalSetting("watch-expressions", []).set(["point.x + n", "list", "nothingThere"]); })`);
        await openProgram(d, 1);
        await sleep(1000);
        await d.see(`T.module("models/breakpoints/breakpoints.js").then(({ BreakpointManager }) => BreakpointManager.BreakpointManager.instance().setBreakpoint(code, 23, 0, "", true, false, "USER_ACTION"))`);
        await d.inProgram("setTimeout(() => outer(4), 0)");
        await d.until(`T.all(".call-frame-item").length > 0`);
        await sleep(700);
        const tree = () => d.see(`T.all(".scope-chain-sidebar-pane-section, .scope-chain-sidebar-pane .object-properties-section").length + "\\n" + T.all(".scope-chain-sidebar-pane-section-header, .name-and-value").filter(T.shown).map(e => T.text(e).replace(/\\n/g, " ")).join("\\n")`);
        say("closed", await tree());
        for (const name of ["point", "map", "list", "Module"]) {
            await d.click(`T.all(".name-and-value, .scope-chain-sidebar-pane-section-header").filter(T.shown).find(e => T.text(e).replace(/\\n/g, " ").startsWith(${JSON.stringify(name)}))`, { dx: 5 });
            await d.key("ArrowRight");
            await sleep(400);
        }
        say("open", await tree());
        await sleep(500);
        await d.click(`T.all(".expandable-view-title").filter(T.shown).find(e => T.text(e).startsWith("Watch"))`);
        await sleep(1000);
        say("watch", await d.text(".watch-expression-object-header, .watch-expression-title, .watch-expression"));
        await d.shoot("watch");
    },
    async links(d, say) {
        await d.view("console");
        for (const text of ["throwing()", "console.error(new Error('made'))", "try { throwing() } catch (e) { console.log(e) }"]) {
            await run(d, text);
            say(text, await d.see(`T.all(".console-message-wrapper .devtools-link").filter(T.shown).map(T.text).join("\\n")`));
        }
        await run(d, "throwing()");
        await d.click(`T.all(".console-message-wrapper .devtools-link").find(e => /devtools-program.mjs:28/.test(T.text(e)))`);
        await sleep(1500);
        say("after a click", await d.see(`JSON.stringify([T.text(T.all(".main-tabbed-pane .tabbed-pane-header-tab.selected")[0] ?? document.body).slice(0, 60), T.all(".sources-toolbar").map(T.text).join(" ").slice(0, 60)])`));
        await d.shoot("link");
    },
    async edit(d, say) {
        await openProgram(d, 1);
        await sleep(1000);
        say("edit", await d.see(`(async () => {
            const { DebuggerModel, TargetManager } = await T.module("core/sdk/sdk.js");
            const m = TargetManager.TargetManager.instance().rootTarget().model(DebuggerModel.DebuggerModel);
            const s = m.scripts().find(s => s.sourceURL.endsWith("devtools-program.mjs"));
            const { content } = await s.requestContentData().then(c => ({ content: c.text }));
            const text = content.replace("label + sum", "'edited ' + label + sum");
            const r = await m.agent.invoke_setScriptSource({ scriptId: s.scriptId, scriptSource: text, allowTopFrameEditing: true });
            return r.getError() ? "refused: " + r.getError() : "status: " + r.status;
        })()`));
        await d.view("console");
        say("result", await run(d, "outer(4).at(-1)"));
    },
    async performance(d, say) {
        await d.view("timeline");
        await sleep(1000);
        await d.act("timeline.toggle-recording");
        await sleep(1500);
        await d.inProgram("busyCalls(3000)");
        await sleep(3000);
        await d.act("timeline.toggle-recording");
        await sleep(4000);
        // the first click only closes the help that a new profile shows
        await d.click(byText(".tabbed-pane-header-tab", "Bottom-up"));
        for (const tab of ["Bottom-up", "Call tree"]) {
            await d.click(byText(".tabbed-pane-header-tab", tab));
            await sleep(500);
            await d.click(`T.all(".timeline-tree-view tr.data-grid-data-grid-node").filter(T.shown).find(e => /${tab === "Call tree" ? "anonymous" : "busyLoop"}/.test(T.text(e)))`);
            await d.key("ArrowRight", 1); // with all that is in it
            await sleep(700);
            // times as parts of what the program ran, to the next tenth
            const table = (await d.see(`T.all(".timeline-tree-view tr.data-grid-data-grid-node").filter(T.shown).map(e => T.text(e).replace(/\\n/g, " | ")).join("\\n")`)).split("\n")
                .map(l => /^([\d.,]+) ms.*? \| ([\d.,]+) ms.*? \| (.*)$/.exec(l)).filter(Boolean).map(m => [Number(m[1].replaceAll(",", "")), Number(m[2].replaceAll(",", "")), m[3]]);
            const all = Math.max(...table.filter(r => /busy/.test(r[2])).map(r => r[1]));
            say(tab, table.filter(r => /busy|anonymous/.test(r[2])).map(r => `${(r[0] / all).toFixed(1)} ${(r[1] / all).toFixed(1)} ${r[2]}`).join("\n"));
            await d.shoot("performance-" + tab.replace(" ", "-"));
        }
    },
    async coverage(d, say) {
        await d.view("coverage");
        await d.act("coverage.toggle-recording").catch(e => say("no coverage", e.message));
        await d.inProgram("outer(4)");
        await sleep(1500);
        say("coverage", await d.text(".coverage-results"));
    },
    async memory(d, say) {
        await d.view("heap-profiler");
        const take = async () => { await d.act("profiler.heap-toggle-recording"); await sleep(5000); };
        const choose = (from, to) => d.see(`(() => { for (const s of T.all("select")) { const o = [...s.options].find(o => o.text === ${JSON.stringify(to)});
            if (o) { s.value = o.value; s.dispatchEvent(new Event("change")); return "chosen"; } } return "no " + ${JSON.stringify(to)}; })()`);
        const own = text => text.split("\n").filter(l => /Leaked|Point/.test(l)).join("\n");
        await d.inProgram("leak(100)");
        await take();
        say("summary", own(await d.rows()));
        await d.click(`T.all("tr.data-grid-data-grid-node").filter(T.shown).find(e => /^Leaked/.test(T.text(e)))`, { dx: 20 });
        await d.key("ArrowRight"); await sleep(500);
        await d.click(`T.all("tr.data-grid-data-grid-node").filter(T.shown).find(e => /^Leaked@/.test(T.text(e)))`, { dx: 60 });
        await sleep(1500);
        say("the retainers of one", (await d.see(`T.all(".retaining-paths-view tr.data-grid-data-grid-node, .heap-snapshot-view .retainers tr").filter(T.shown).map(e => T.text(e).replace(/\\n/g, " | ")).join("\\n")`)));
        await d.shoot("memory-retainers");
        say("containment", await choose("", "Containment")); await sleep(1500);
        say("containment", await d.rows());
        await d.view("heap-profiler");
        await d.inProgram("leak(50)");
        await d.click(`T.all(".profile-launcher-view-tree-item, .profiles-tree-sidebar li").find(e => /Profiles/.test(T.text(e)))`).catch(e => say("launcher", e.message));
        await take();
        say("comparison", await choose("", "Comparison")); await sleep(2000);
        say("comparison", own(await d.rows()));
        await d.shoot("memory-comparison");
    },
    async allocations(d, say) {
        for (const kind of ["Allocation sampling", "Allocations on timeline"]) {
            await d.view("heap-profiler");
            await d.click(`T.all(".tree-element-title, li").filter(T.shown).find(e => T.text(e) === "Profiles")`).catch(e => say("launcher", e.message));
            await d.click(`T.all("label, devtools-radio, input[type=radio]").filter(T.shown).find(e => T.text(e).startsWith(${JSON.stringify(kind)}))`, { dx: 8, dy: 8 });
            await d.act("profiler.heap-toggle-recording");
            await sleep(1500);
            await d.inProgram("leak(20000)");
            await sleep(1500);
            await d.act("profiler.heap-toggle-recording");
            await sleep(5000);
            say(kind, (await d.see(`T.all("tr.data-grid-data-grid-node").filter(T.shown).map(T.text).map(t => t.replace(/\\n/g, " | ")).join("\\n")`)).split("\n").slice(0, 25).join("\n"));
            await d.shoot(kind.replaceAll(" ", "-"));
        }
    },
    // what can be done with a stopped program besides the steps
    async frames(d, say) {
        await openProgram(d, 1);
        await sleep(1000);
        const place = title => d.see(`T.all(".paused-message, .call-frame-item, .async-header").filter(T.shown).map(T.text).join("\\n")`).then(t => say(title, t));
        const paused = () => d.until(`T.all(".call-frame-item").filter(T.shown).length > 0`).then(() => sleep(700));
        const running = () => d.until(`T.all(".call-frame-item").filter(T.shown).length === 0`);
        const go = async () => { await d.act("debugger.toggle-pause"); await running(); };
        const model = body => d.see(`(async () => { const { DebuggerModel, TargetManager } = await T.module("core/sdk/sdk.js");
            const model = TargetManager.TargetManager.instance().rootTarget().model(DebuggerModel.DebuggerModel), frames = model.debuggerPausedDetails()?.callFrames; ${body} })()`);
        const stop = line => d.see(`T.module("models/breakpoints/breakpoints.js").then(async ({ BreakpointManager }) => { globalThis.point = await BreakpointManager.BreakpointManager.instance().setBreakpoint(code, ${line - 1}, 0, "", true, false, "USER_ACTION"); })`);
        const clear = () => d.see("point.remove(false)");
        const select = name => d.click(`T.all(".call-frame-item").filter(T.shown).find(e => T.text(e).startsWith(${JSON.stringify(name)}))`);

        await stop(17);
        await d.inProgram("setTimeout(() => outer(4), 0)");
        await paused();
        for (const name of ["inner", "outer"]) {
            await d.view("sources"); await select(name); await sleep(300);
            await d.view("console");
            for (const text of name === "inner" ? ["n + label", "sum = 50", "this", "arguments.length", "text"] : ["point.length", "n + 1", "inner(2, 'again ')", "moved", "text", "sum"])
                say(name + " > " + text, await run(d, text));
            await d.type(name === "inner" ? "lab" : "mov");
            await d.until(`T.all(".cm-tooltip-autocomplete").length > 0`, 3000).catch(() => {});
            say("completion in " + name, await d.see(`T.all(".cm-tooltip-autocomplete li").slice(0, 4).map(T.text).join("\\n")`));
            await closeList(d); await d.key("a", 2); await d.key("Backspace");
        }
        await d.view("sources");
        say("restart is possible", await model(`return JSON.stringify(frames.map(f => [f.functionName, f.canBeRestarted]))`));
        await model(`await frames[1].restart()`); await sleep(500); await paused(); await place("restarted");
        await d.act("debugger.toggle-pause"); await sleep(700); await paused(); await place("again at the breakpoint");
        await clear();
        await model(`await model.scripts().find(s => s.sourceURL.endsWith("devtools-program.mjs")).rawLocation(17, 4).continueToLocation()`); await sleep(700); await paused(); await place("run to a line");
        await go();

        // the ignore list: a step does not stop in the function, and its frame is hidden
        await stop(24);
        await d.inProgram("setTimeout(() => outer(4), 0)"); await paused();
        await model(`const s = model.scripts().find(s => s.sourceURL.endsWith("devtools-program.mjs"));
            await model.agent.invoke_setBlackboxedRanges({ scriptId: s.scriptId, positions: [{ lineNumber: 11, columnNumber: 0 }, { lineNumber: 18, columnNumber: 1 }] })`);
        await d.act("debugger.step-into"); await sleep(400); await paused(); await place("a step into what is ignored");
        await model(`const s = model.scripts().find(s => s.sourceURL.endsWith("devtools-program.mjs")); await model.agent.invoke_setBlackboxedRanges({ scriptId: s.scriptId, positions: [] })`);
        await go(); await clear();

        await d.inProgram("setTimeout(() => { globalThis.end = false; while (!globalThis.end) busyLoop(1000); }, 0)");
        await sleep(300);
        await d.act("debugger.toggle-pause"); await paused();
        say("paused in a loop", await model(`return frames.map(f => f.functionName || "(anonymous)").filter(n => n !== "busyLoop").join(" ")`));
        await d.view("console"); await run(d, "globalThis.end = true"); await d.view("sources"); await go();

        await stop(17);
        await d.act("debugger.toggle-breakpoints-active");
        await d.inProgram("setTimeout(() => { outer(4); console.log('went by'); }, 0)"); await sleep(700);
        await place("without breakpoints");
        await d.view("console"); say("without breakpoints", await messages(d).then(t => String(t.includes("went by"))));
    },
    // objects that are opened in the console, with what they are asked for only then
    async objects(d, say) {
        await d.view("console");
        const open = async name => {
            const row = `T.all(".object-properties-section li").filter(T.shown).find(e => T.text(e).replace(/\\n/g, " ").replace(" : ", ": ").startsWith(${JSON.stringify(name)}))`;
            if (!await d.see(`!!(${row})`)) return false;
            // the value of an accessor is asked for by a click at its place, everything else opens by its arrow
            if (name.endsWith("(...)")) await d.click(`T.all(".object-value-calculate-value-button", ${row})[0]`);
            else await d.click(row, { dx: 10, dy: 6 });
            await sleep(400);
            return true;
        };
        const show = title => d.see(`T.all(".console-message-wrapper").slice(1).map(T.text).join("\\n").replace(/\\n: ?\\n?/g, ": ")`).then(t => say(title, t));
        for (const [text, ...inside] of [["new Rich()", "[[Prototype]]: Object", "late: (...)", "list: ", "fn: "], ["new Map([[{ k: 1 }, new Set([5])]])", "0: "],
            ["({ f: outer, p: Point })", "f: ", "[[Scopes]]", "p: "], ["[Point]", "0: ", "[[Scopes]]"], ["Promise.resolve({ a: 1 })", "[[PromiseResult]]"], ["(function* gen() { yield 1; })()", "[[Prototype]]"],
            ["new Proxy({ a: 1 }, { get: () => 5 })", "[[Target]]"], ["new Rich().buffer", "[[Uint8Array]]"], ["Object.create({ up: 1 }, { hid: { value: 2 }, acc: { get() { return 3; }, enumerable: true } })", "acc: (...)"],
            ["new WeakRef(Point)", "[[WeakRefTarget]]"], ["/a(b)/dg"], ["new Date(NaN)"], ["[(() => 1).bind(null, 2)]", "0: ", "[[BoundArgs]]"], ["new String('ab')"]]) {
            await run(d, text);
            const root = `T.all(".object-properties-section-root-element").filter(T.shown).at(-1)`;
            if (await d.see(`!!(${root})`)) await d.click(root, { dx: 10, dy: 6 });
            await sleep(500);
            await show(text);
            for (const name of inside) await open(name) ? await show(text + ", " + name) : say(text, "\nFAILED: no " + name);
        }
    },
    async maps(d, say) {
        await openProgram(d, 1);
        await sleep(1000);
        const find = name => `(await T.module("models/workspace/workspace.js")).Workspace.WorkspaceImpl.instance().uiSourceCodes().find(u => u.url().endsWith(${JSON.stringify(name)}))`;
        say("sources", await d.see(`(async () => (await T.module("models/workspace/workspace.js")).Workspace.WorkspaceImpl.instance().uiSourceCodes().map(u => u.url().replace(/.*\\//, "")).filter(u => /small|before/.test(u)).sort().join("\\n"))()`));
        await d.see(`(async () => { const code = ${find("before.js")}; const { BreakpointManager } = await T.module("models/breakpoints/breakpoints.js");
            globalThis.point = await BreakpointManager.BreakpointManager.instance().setBreakpoint(code, 3, 0, "", true, false, "USER_ACTION"); })()`);
        await d.inProgram("setTimeout(() => mapped(4), 0)");
        await d.until(`T.all(".call-frame-item").filter(T.shown).length > 0`); await sleep(1000);
        say("stopped in what it was made from", await d.see(`[".call-frame-item", ".cm-executionLine", ".scope-chain-sidebar-pane .name-and-value"].map(s => T.all(s).filter(T.shown).map(T.text).join("\\n")).join("\\n-\\n")`));
        await d.view("console");
        for (const text of ["doubled", "value + 1"]) say(text, await run(d, text));
        await d.act("debugger.toggle-pause");
        for (const [text, regexp] of [["doubled", false], ["class \\w+ \\{", true]])
            say("search " + text, await d.see(`(async () => { const { DebuggerModel, TargetManager } = await T.module("core/sdk/sdk.js"), r = [];
                for (const s of TargetManager.TargetManager.instance().rootTarget().model(DebuggerModel.DebuggerModel).scripts()) if (/small|devtools-program/.test(s.sourceURL))
                    for (const m of await s.searchInContent(${JSON.stringify(text)}, true, ${regexp})) r.push(s.sourceURL.replace(/.*\\//, "") + ":" + m.lineNumber + " " + m.lineContent.slice(0, 60));
                return r.join("\\n"); })()`));
    },
    async wasm(d, say) {
        await openProgram(d, 1);
        await sleep(1000);
        await d.inProgram("loadWasm()"); await sleep(1500);
        say("sources", await d.see(`(async () => (await T.module("models/workspace/workspace.js")).Workspace.WorkspaceImpl.instance().uiSourceCodes().map(u => u.url()).filter(u => /wasm/.test(u)).join("\\n"))()`));
        say("text", await d.see(`(async () => { const { Workspace } = await T.module("models/workspace/workspace.js"), { Revealer } = await T.module("core/common/common.js");
            globalThis.code = Workspace.WorkspaceImpl.instance().uiSourceCodes().find(u => /wasm/.test(u.url()));
            await Revealer.reveal(code.uiLocation(0, 173)); await new Promise(r => setTimeout(r, 1500)); return T.all(".cm-line").filter(T.shown).map(T.text).filter(l => /func|import|export|call/.test(l)).join("\\n"); })()`));
        await d.see(`T.module("models/breakpoints/breakpoints.js").then(async ({ BreakpointManager }) => { globalThis.point = await BreakpointManager.BreakpointManager.instance().setBreakpoint(code, 0, 173, "", true, false, "USER_ACTION"); })`);
        await d.inProgram("setTimeout(() => twice(5), 0)");
        await d.until(`T.all(".call-frame-item").filter(T.shown).length > 0`).then(() => sleep(1000), e => say("no stop", e.message));
        say("stopped", await d.see(`[".call-frame-item", ".cm-executionLine", ".scope-chain-sidebar-pane-section-header, .scope-chain-sidebar-pane .name-and-value"].map(s => T.all(s).filter(T.shown).map(T.text).join("\\n")).join("\\n-\\n")`));
        await d.shoot("wasm-stopped");
        for (const action of ["debugger.step-over", "debugger.step-into", "debugger.step-out"]) {
            await d.act(action); await sleep(700);
            say(action, await d.see(`[".call-frame-item", ".cm-executionLine"].map(s => T.all(s).filter(T.shown).map(T.text).join("\\n")).join("\\n-\\n")`));
        }
        await d.see(`point.remove(false)`); await d.act("debugger.toggle-pause"); await sleep(300);
        await d.view("timeline"); await sleep(1000);
        await d.act("timeline.toggle-recording"); await sleep(1500);
        await d.inProgram("wasmCalls(100)"); await sleep(3000);
        await d.act("timeline.toggle-recording"); await sleep(4000);
        await d.click(byText(".tabbed-pane-header-tab", "Bottom-up"));
        await d.click(byText(".tabbed-pane-header-tab", "Bottom-up")); await sleep(500);
        say("profile", await d.see(`T.all(".timeline-tree-view tr.data-grid-data-grid-node").filter(T.shown).map(e => T.text(e).replace(/\\n/g, " | ")).join("\\n")`));
        await d.shoot("wasm-profile");
    },
    // expressions that the console keeps up to date
    async pins(d, say) {
        await d.view("console");
        await d.act("console.create-pin"); await sleep(500);
        await d.type("[1, 2].map(x => x * globalThis.factor)"); await d.key("Enter"); await sleep(800);
        say("before", await d.text(".console-pin"));
        await d.inProgram("globalThis.factor = 21"); await sleep(1200);
        say("after", await d.text(".console-pin"));
    },
    async snippets(d, say) {
        await d.view("console");
        const text = "const five = 5; class Made { v = five }\\nconsole.log('in the snippet', new Made());\\nnew Error('here').stack + outer(1).length";
        const evaluate = () => d.see(`T.module("panels/snippets/snippets.js").then(async ({ ScriptSnippetFileSystem: S }) => { const p = S.findSnippetsProject();
            const [snippet = await p.createFile("", null, "${text}")] = p.uiSourceCodes(); await S.evaluateScriptSnippet(snippet); })`);
        await evaluate(); await sleep(800);
        say("once", await messages(d));
        await evaluate(); await sleep(800); // its constants are declared again
        say("twice", await messages(d));
    },
    async search(d, say) {
        await openProgram(d, 1);
        for (const [query, exact, pattern] of [["doubled", true, false], ["RETURN T", false, false], ["let \\w+ = 0", true, true], ["[", false, true]])
            say(query, await d.see(`T.module("core/sdk/sdk.js").then(async ({ DebuggerModel, TargetManager }) => {
                const script = TargetManager.TargetManager.instance().rootTarget().model(DebuggerModel.DebuggerModel).scripts().find(s => s.sourceURL.endsWith("devtools-program.mjs"));
                return JSON.stringify((await script.searchInContent(${JSON.stringify(query)}, ${exact}, ${pattern})).map(m => [m.lineNumber, m.columnNumber, m.matchLength]));
            })`));
        await d.act("sources.search"); await sleep(600);
        await d.type("doubled"); await d.key("Enter"); await sleep(1500);
        say("in all files", await d.text(".search-result, .search-match, .search-view .search-message"));
    },
    // the bytes of a memory
    async bytes(d, say) {
        await d.view("console");
        for (const [title, text] of [["memory", "globalThis.memory = new WebAssembly.Memory({ initial: 1 })"], ["view", "new DataView(new ArrayBuffer(64), 16, 32)"],
            ["array", "globalThis.numbers = new Uint8Array(4096).map((_, i) => i * 7)"], ["buffer of a memory", "memory.buffer"], ["buffer", "numbers.buffer"]]) {
            say(title, await d.see(`(async () => {
                const { RuntimeModel, TargetManager } = await T.module("core/sdk/sdk.js"), { LinearMemoryInspectorController: L } = await T.module("panels/linear_memory_inspector/linear_memory_inspector.js");
                const context = TargetManager.TargetManager.instance().rootTarget().model(RuntimeModel.RuntimeModel).executionContexts()[0];
                const { object } = await context.evaluate({ expression: ${JSON.stringify(text)} }, false, false);
                await L.LinearMemoryInspectorController.instance().reveal({ object }, false);
                await new Promise(r => setTimeout(r, 1200));
                const shown = kind => T.all("*").filter(T.shown).filter(e => kind.test(e.className));
                return object.description + "\\n" + shown(/tabbed-pane-header-tab-title/).map(T.text).join(", ") + "\\n" + shown(/byte-cell/).slice(0, 48).map(T.text).join(" ");
            })()`));
        }
    },
    async ignored(d, say) {
        await openProgram(d, 1);
        const paused = () => d.until(`T.all(".call-frame-item").length > 0`).then(() => sleep(700));
        const running = () => d.until(`T.all(".call-frame-item").filter(T.shown).length === 0`);
        const frames = async title => say(title, await d.text(".paused-message, .call-frame-item, .call-stack-sidebar-pane"));
        await d.see(`T.module("models/breakpoints/breakpoints.js").then(({ BreakpointManager: B }) => B.BreakpointManager.instance().setBreakpoint(code, 16, 0, "", true, false, "USER_ACTION"))`);
        await d.inProgram("setTimeout(() => outer(4), 0)"); await paused();
        for (const name of ["label", "n"]) {
            // the first one in the lines of the function that stopped
            const [x, y] = await d.see(`(() => { for (const line of T.all(".cm-line").filter(T.shown).filter(l => /function inner|const text = label/.test(l.textContent))) {
                const w = document.createTreeWalker(line, NodeFilter.SHOW_TEXT);
                for (let n; n = w.nextNode(); ) { const i = n.data.search(/\\b${name}\\b/); if (i < 0) continue;
                    const r = document.createRange(); r.setStart(n, i); r.setEnd(n, i + 1); const b = r.getBoundingClientRect(); return [b.x + 3, b.y + 6]; } } })()`);
            for (const [dx, dy] of [[-40, 60], [0, 0], [1, 0]]) { await d.page.ask("Input.dispatchMouseEvent", { type: "mouseMoved", x: x + dx, y: y + dy }); await sleep(150); }
            await sleep(1100);
            say("mouse over " + name, await d.see(`(() => { let e = document, inner; while ((inner = (e.shadowRoot ?? e).elementFromPoint?.(${x + 2}, ${y - 26})) && inner !== e) e = inner; return T.text(e); })()`));
        }
        await d.act("debugger.toggle-pause"); await running();

        await d.act("debugger.toggle-breakpoints-active");
        await d.inProgram("setTimeout(() => console.log('went to', outer(4).at(-1)), 0)"); await sleep(800);
        await frames("breakpoints switched off");
        await d.act("debugger.toggle-breakpoints-active");
        await d.inProgram("setTimeout(() => outer(4), 0)"); await paused();
        await frames("and on");
        await d.act("debugger.toggle-pause"); await running();

        say("on the list", await d.see(`T.module("models/workspace/workspace.js").then(async ({ IgnoreListManager, Workspace }) => {
            const list = IgnoreListManager.IgnoreListManager.instance(), code = Workspace.WorkspaceImpl.instance().uiSourceCodes().find(u => u.url().endsWith("devtools-program.mjs") && u.project().type() === "network");
            list.ignoreListUISourceCode(code); await new Promise(r => setTimeout(r, 500)); return list.isUserOrSourceMapIgnoreListedUISourceCode(code); })`));
        await d.inProgram("setTimeout(function mine() { debugger; outer(2); return 1; }, 0)"); await paused();
        await frames("stopped");
        // a step into from an ignored function goes on in node's own code
        for (const how of ["into", "into", "over"]) { await d.act("debugger.step-" + how); await sleep(300); await paused(); await frames("step " + how); }
        await d.act("debugger.toggle-pause"); await sleep(500);
        await d.view("console"); say("console", await messages(d));
    },
    async variable(d, say) {
        await d.view("console");
        await d.see(`(async () => {
            const { ConsoleModel, RuntimeModel, TargetManager } = await T.module("core/sdk/sdk.js"), target = TargetManager.TargetManager.instance().rootTarget();
            const context = target.model(RuntimeModel.RuntimeModel).executionContexts()[0];
            const { object } = await context.evaluate({ expression: "({ a: [1, { b: 2 }], m: new Map([[1, 2]]) })" }, false, false);
            await target.model(ConsoleModel.ConsoleModel).saveToTempVariable(context, object);
        })()`);
        await sleep(500);
        say("stored", await messages(d));
        for (const text of ["JSON.stringify(temp1) + temp1.m.size", "queryObjects(Point)", "new Point(1, 2) && queryObjects(Point)"]) say(text, await run(d, text));
        await d.act("components.collect-garbage");
    },
};
