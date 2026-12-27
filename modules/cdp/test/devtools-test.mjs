// Copyright (c) Ammar Ahmed. MIT license, see LICENSE.
//
// Drives Chrome's DevTools with a program that our engine runs, and with the same program in node, and compares what the panels show.
//
//   node devtools-test.mjs --chrome CHROME --server BUILD/devtools-server [--out DIR] [PART...]
//
// CHROME is a "Chrome for Testing" (the headless shell has no DevTools). It gets a profile of its own under DIR and can reach nothing but
// 127.0.0.1. Without --chrome the test is skipped. DIR gets the texts of both runs, screenshots and all messages of our server.
import { spawn } from "node:child_process";
import fs from "node:fs";
import path from "node:path";
import os from "node:os";
import parts, { compared } from "./devtools-parts.mjs";

const options = { out: "", chrome: "", server: "" }, wanted = [];
for (let i = 2; i < process.argv.length; i++) {
    const a = process.argv[i];
    if (a.startsWith("--")) options[a.slice(2)] = process.argv[++i];
    else wanted.push(a);
}
if (!options.chrome) { console.log("skipped: no --chrome"); process.exit(0); }
const out = path.resolve(options.out || fs.mkdtempSync(path.join(os.tmpdir(), "devtools-")));
fs.mkdirSync(out, { recursive: true });
const program = path.join(import.meta.dirname, "devtools-program.mjs");
const running = new Set();
const sleep = ms => new Promise(r => setTimeout(r, ms));
const start = (command, args, stdio) => {
    const p = spawn(command, args, { stdio });
    running.add(p);
    p.on("exit", () => running.delete(p));
    return p;
};
const stopAll = () => { for (const p of running) p.kill("SIGKILL"); };
process.on("exit", stopAll);

class Connection {
    static async to(url) {
        const c = new Connection();
        c.socket = new WebSocket(url);
        c.id = 0; c.waits = new Map(); c.on = () => {};
        c.socket.onmessage = m => {
            const d = JSON.parse(m.data);
            if (d.id) { c.waits.get(d.id)?.(d); c.waits.delete(d.id); } else c.on(d);
        };
        // whoever still waits when the other side is gone would wait for ever
        c.socket.onclose = () => { for (const w of c.waits.values()) w({ error: { message: "the connection is closed" } }); c.waits.clear(); };
        await new Promise((yes, no) => { c.socket.onopen = yes; c.socket.onerror = () => no(Error("no connection to " + url)); });
        return c;
    }
    ask(method, params = {}) {
        return new Promise((yes, no) => {
            if (this.socket.readyState !== 1) return no(Error(method + ": the connection is closed"));
            this.waits.set(++this.id, d => d.error ? no(Error(method + ": " + d.error.message)) : yes(d.result));
            this.socket.send(JSON.stringify({ id: this.id, method, params }));
        });
    }
}

// What the page gets: ways through the shadow roots of its widgets.
const inPage = `globalThis.T = {
    *walk(root) { for (const e of root.children) { yield e; if (e.shadowRoot) yield* T.walk(e.shadowRoot); yield* T.walk(e); } },
    all(selector, root = document.body) { const r = []; if (root.shadowRoot) for (const e of T.walk(root.shadowRoot)) if (e.matches(selector)) r.push(e);
        for (const e of T.walk(root)) if (e.matches(selector)) r.push(e); return r; },
    shown(e) { const b = e.getBoundingClientRect(); return b.width > 0 && b.height > 0 && e.checkVisibility(); },
    text(root) {
        let s = "";
        const go = n => {
            if (n.nodeType === 3) { s += n.data; return; }
            if (n.nodeType !== 1 && n.nodeType !== 11) return;
            if (n.nodeType === 1) {
                if (["STYLE", "SCRIPT", "DEVTOOLS-ICON"].includes(n.tagName)) return;
                const style = getComputedStyle(n);
                if (style.display === "none" || style.visibility === "hidden") return;
                if (n.tagName === "SLOT") { n.assignedNodes().forEach(go); return; }
            }
            const block = n.nodeType === 1 && !/^(inline|contents)/.test(getComputedStyle(n).display);
            if (block && s && !s.endsWith("\\n")) s += "\\n";
            (n.shadowRoot ?? n).childNodes.forEach(go);
            if (block && s && !s.endsWith("\\n")) s += "\\n";
        };
        go(root);
        return s.replace(/[\\u200b\\ufeff]/g, "").replace(/\\u00a0/g, " ").split("\\n").map(l => l.trimEnd()).filter(l => l).join("\\n");
    },
    module(name) { return import(new URL(name, "devtools://devtools/bundled/").href); },
};`;

class DevTools {
    async open(which, name) {
        this.which = which;
        this.problems = [];
        const port = which === "node" ? 9341 : 9342;
        this.program = which === "node" ? start(process.execPath, ["--inspect=127.0.0.1:" + port, program], "ignore")
            : start(options.server, ["--port", port, "--log", path.join(out, `messages-${name}.log`), program], "ignore");
        let target;
        for (let i = 0; i < 100 && !target; i++) {
            await sleep(50);
            target = await fetch(`http://127.0.0.1:${port}/json/list`).then(r => r.json()).then(l => l[0], () => null);
        }
        if (!target) throw Error("the program does not listen");
        const chrome = this.chrome = start(options.chrome, ["--headless=new", "--remote-debugging-port=0",
            "--user-data-dir=" + fs.mkdtempSync(path.join(out, "profile-")), "--no-first-run", "--disable-gpu", "--window-size=1600,1200",
            // it shows nothing but its own page and can ask nobody else
            "--no-sandbox", "--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE 127.0.0.1", "--no-proxy-server", "--disable-component-update",
            "--disable-background-networking", "--disable-sync", "--password-store=basic", "about:blank"], ["ignore", "ignore", "pipe"]);
        const browser = await new Promise((yes, no) => {
            let text = "";
            chrome.stderr.on("data", d => { const m = /DevTools listening on (ws:\S+)/.exec(text += d); if (m) yes(m[1]); });
            chrome.on("exit", () => no(Error("Chrome ended: " + text.slice(0, 500))));
        });
        const b = await Connection.to(browser);
        const { targetId } = await b.ask("Target.createTarget", { url: "about:blank" });
        this.page = await Connection.to(`ws://127.0.0.1:${new URL(browser).port}/devtools/page/${targetId}`);
        this.page.on = d => this.note(d);
        for (const domain of ["Runtime", "Log", "Page"]) await this.page.ask(domain + ".enable");
        await this.page.ask("Page.addScriptToEvaluateOnNewDocument", { source: inPage });
        await this.page.ask("Page.navigate", { url: `devtools://devtools/bundled/js_app.html?ws=127.0.0.1:${port}/${target.id}` });
        await this.until(`T.all(".console-message-wrapper").length > 0`);
    }
    note({ method, params }) {
        if (method === "Runtime.exceptionThrown") {
            const e = params.exceptionDetails;
            this.problems.push("exception: " + (e.exception?.description ?? e.text));
        } else if (method === "Runtime.consoleAPICalled" && /^(error|warning|assert)$/.test(params.type)) {
            this.problems.push(params.type + ": " + params.args.map(a => a.value ?? a.description).join(" "));
        }
    }
    async close() {
        this.program.kill("SIGKILL");
        this.chrome.kill("SIGKILL");
        await sleep(300);
    }
    // The value of an expression in DevTools' own page
    async see(expression) {
        const r = await this.page.ask("Runtime.evaluate", { expression, returnByValue: true, awaitPromise: true });
        if (r.exceptionDetails) throw Error(expression + ": " + (r.exceptionDetails.exception?.description ?? r.exceptionDetails.text));
        return r.result.value;
    }
    async until(expression, ms = 8000) {
        for (const end = Date.now() + ms; Date.now() < end; await sleep(50)) if (await this.see(expression).catch(() => false)) return;
        await this.shoot("stuck");
        throw Error("in vain: " + expression);
    }
    async view(name) {
        await this.see(`T.module("ui/legacy/legacy.js").then(m => m.ViewManager.ViewManager.instance().showView(${JSON.stringify(name)}))`);
        await sleep(200);
    }
    text(selector) { return this.see(`T.all(${JSON.stringify(selector)}).filter(T.shown).map(T.text).join("\\n")`); }
    // `find`: an expression for an element
    async click(find, { button = "left", count = 1, dx, dy } = {}) {
        await this.until(`!!(${find})`);
        const [x, y] = await this.see(`(e => { e.scrollIntoViewIfNeeded(); const b = e.getBoundingClientRect();
            return [b.x + ${dx ?? "b.width / 2"}, b.y + ${dy ?? "b.height / 2"}]; })(${find})`);
        const at = { x, y, button, clickCount: count };
        await this.page.ask("Input.dispatchMouseEvent", { ...at, type: "mouseMoved", button: "none" });
        await this.page.ask("Input.dispatchMouseEvent", { ...at, type: "mousePressed" });
        await this.page.ask("Input.dispatchMouseEvent", { ...at, type: "mouseReleased" });
        await sleep(150);
    }
    // An action of DevTools by its name, as its key would start it
    async act(name) {
        await this.see(`T.module("ui/legacy/legacy.js").then(m => { m.ActionRegistry.ActionRegistry.instance().getAction(${JSON.stringify(name)}).execute(); })`);
        await sleep(200);
    }
    // An expression in the program, without the console
    async inProgram(expression) {
        await this.see(`T.module("core/sdk/sdk.js").then(m => { m.TargetManager.TargetManager.instance().rootTarget().runtimeAgent().invoke_evaluate({ expression: ${JSON.stringify(expression)} }); })`);
    }
    // The rows of the tables that show, each on one line
    rows() { return this.see(`T.all("tr.data-grid-data-grid-node").filter(T.shown).map(e => T.text(e).replace(/\\n/g, " | ")).join("\\n")`); }
    async type(text) { await this.page.ask("Input.insertText", { text }); await sleep(50); }
    async key(key, modifiers = 0) {
        const codes = { Enter: 13, Escape: 27, Tab: 9, ArrowRight: 39, ArrowDown: 40, F8: 119, F9: 120, F10: 121, F11: 122, Backspace: 8 };
        const code = codes[key] ?? key.toUpperCase().charCodeAt(0);
        const e = { key, code: codes[key] ? key : "Key" + key.toUpperCase(), windowsVirtualKeyCode: code, modifiers };
        await this.page.ask("Input.dispatchKeyEvent", { ...e, type: "keyDown", ...(key === "Enter" ? { text: "\r" } : {}) });
        await this.page.ask("Input.dispatchKeyEvent", { ...e, type: "keyUp" });
        await sleep(100);
    }
    async shoot(name) {
        const { data } = await this.page.ask("Page.captureScreenshot");
        fs.writeFileSync(path.join(out, `${this.which}-${name}.png`), Buffer.from(data, "base64"));
    }
}

const results = {}, failed = [];
for (const which of ["node", "ours"]) {
    results[which] = {};
    for (const [name, part] of Object.entries(parts)) {
        if (wanted.length && !wanted.includes(name)) continue;
        const d = new DevTools(), lines = [];
        const say = (title, text) => lines.push("## " + title, String(text).replaceAll(/(?:file:\/\/)?\/[^\s"']*\/devtools-program\.mjs/g, "PROGRAM").replaceAll(/\bVM\d+/g, "VM"), "");
        const timer = setTimeout(() => { lines.push("TOO SLOW"); d.chrome?.kill("SIGKILL"); d.program?.kill("SIGKILL"); d.page?.waits.forEach(w => w({ error: { message: "too slow" } })); }, 90000);
        try {
            await d.open(which, name);
            await part(d, say);
            await d.shoot(name);
        } catch (e) {
            lines.push("FAILED " + e.message);
            await Promise.race([d.shoot(name + "-failed").catch(() => {}), sleep(2000)]);
        }
        clearTimeout(timer);
        say("problems of the page", d.problems.filter(p => !/Request Network\.|gating model/.test(p)).join("\n"));
        await d.close();
        results[which][name] = lines.join("\n");
        fs.writeFileSync(path.join(out, `${which}-${name}.txt`), results[which][name]);
        const same = compared[name] ?? (t => t);
        if (which === "ours" && (same(results.node[name]) !== same(results.ours[name]) || /^(FAILED|TOO SLOW)/m.test(results.ours[name]))) {
            failed.push(name);
            for (const w of ["node", "ours"]) fs.writeFileSync(path.join(out, `${w}-${name}.compared`), same(results[w][name]));
        }
        console.log(which, name, lines.some(l => /^(FAILED|TOO SLOW)/.test(l)) ? "FAILED" : "done");
    }
}
const refused = new Set(Object.keys(results.ours).flatMap(name =>
    [...fs.readFileSync(path.join(out, `messages-${name}.log`), "utf8").matchAll(/^< .*"code":-32601,"message":"'([^']*)'/gm)].map(m => m[1])));
console.log("methods that we do not have:", [...refused].join(" ") || "none");
console.log(failed.length ? "different: " + failed.join(" ") : "nothing new is different");
process.exit(failed.length ? 1 : 0);
