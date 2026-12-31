out = "none";
(function () {
    const log = [], wait = (v) => new Promise((ok) => ok(v));
    async function a(n) { const r = []; for (let i = 0; i < n; i++) r.push(await wait(i)); try { await Promise.reject(new Error("no")); } catch (e) { r.push(e.message); } finally { r.push("f"); } return r.join(); }
    async function* g() { for (let i = 0; i < 4; i++) yield wait(i * 2); }
    (async () => {
        log.push(await a(6)); for await (const x of g()) log.push(x);
        log.push((await Promise.all([1, wait(2), a(1)])).length, (await Promise.allSettled([Promise.reject(1), 2])).map((x) => x.status).join(), await Promise.race([wait(7), 8]), await Promise.any([Promise.reject(0), wait(3)]));
        await wait(1).then((x) => x + 1).then((x) => log.push(x)).finally(() => log.push("e"));
        out = log.join("|");
    })();
})();
