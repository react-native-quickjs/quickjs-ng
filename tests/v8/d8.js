// What programs written for V8's d8 expect to find, on top of $sh (shell.c). Runs in each realm, before mjsunit.js.
(function (global) {
  const sh = $sh;
  // Answers of V8's runtime that say how V8 keeps a thing. An assertion about one holds (after.js).
  const V8_ONLY = global.$V8_ONLY = Symbol("known to V8 only");
  const own = {
    PrepareFunctionForOptimization(f) { sh.hot(f, 1); },
    EnsureFeedbackVectorForFunction(f) { sh.hot(f, 1); },
    CompileBaseline(f) { sh.hot(f, 1); },
    OptimizeFunctionOnNextCall(f) { sh.hot(f, 2); },
    OptimizeMaglevOnNextCall(f) { sh.hot(f, 2); },
    // IsFunction, MaybeDeopted, Optimized, TurboFanned, OptimizeMaglevOptimizesToTurbofan
    GetOptimizationStatus: () => 1 | 1 << 2 | 1 << 3 | 1 << 5 | 1 << 20,
    ArrayBufferDetach(b) { sh.detach(b); }, ArrayBufferDetachForceWasm(b) { sh.detach(b); },
    PerformMicrotaskCheckpoint: () => sh.jobs(), EnqueueMicrotask: (f) => { Promise.resolve().then(f); },
    MajorGCForCompilerTesting: () => sh.gc(), SimulateNewspaceFull: () => sh.gc(),
    Is64Bit: () => true, IsTurbofanEnabled: () => true, IsMaglevEnabled: () => true, IsSparkplugEnabled: () => true, IsAtomicsWaitAllowed: () => true,
    IsConcurrentRecompilationSupported: () => false, IsUndefinedDoubleEnabled: () => false, IsDictPrototypesEnabled: () => false,
    IsBeingInterpreted: () => false, GetUndetectable: () => null,
    MaxSmi: () => 2 ** 31 - 1, IsSmi: (x) => typeof x == "number" && (x | 0) === x && !Object.is(x, -0),
    StringMaxLength: () => 2 ** 29 - 24, InternalizeString: (s) => s, FlattenString: (s) => s, ShareObject: (o) => o, ToFastProperties: (o) => o,
    ConstructConsString: (a, b) => a + b, ConstructSlicedString: (s, i) => s.slice(i), ConstructInternalizedString: (s) => s, ConstructThinString: (s) => s,
    AllocateHeapNumber: () => 0, AllocateHeapNumberWithValue: (x) => x, CreatePrivateSymbol: (s) => Symbol(s), NormalizeElements: (a) => a,
    Equal: (a, b) => a == b, NotEqual: (a, b) => a != b, StrictEqual: (a, b) => a === b, StrictNotEqual: (a, b) => a !== b,
    LessThan: (a, b) => a < b, GreaterThan: (a, b) => a > b, LessThanOrEqual: (a, b) => a <= b, GreaterThanOrEqual: (a, b) => a >= b,
    ToLength: (x) => Math.min(Math.max(Math.trunc(+x) || 0, 0), Number.MAX_SAFE_INTEGER), ToNumber: (x) => +x, ToString: (x) => `${x}`, ToBoolean: (x) => !!x,
    ToName: (x) => typeof x == "symbol" ? x : `${x}`, Call: (f, t, ...a) => Reflect.apply(f, t, a), IsJSReceiver: (x) => Object(x) === x,
    ArrayBufferMaxByteLength: () => 2 ** 32, IsSameHeapObject: (a, b) => Object.is(a, b), AbortJS(s) { throw new Error("abort: " + s); },
    NewRegExpWithBacktrackLimit: (s, f) => new RegExp(s, f), CreateAsyncFromSyncIterator(it) { throw new Error("no AsyncFromSyncIterator"); },
    IterableForEach: (it, f) => { for (const x of it) f(x); }, DoubleToStringWithRadix: (x, r) => x.toString(r), GetHoleNaN: () => NaN,
    IsWasmPartialOOBWriteNoop: () => false, SetAllowAtomicsWait(b) { sh.canBlock(b); },
    AtomicsNumWaitersForTesting: (a, i) => sh.waiters(a, i),
  };
  const nothing = new Set(`DebugPrint HeapObjectVerify NeverOptimizeFunction DeoptimizeFunction DeoptimizeNow ClearFunctionFeedback OptimizeOsr BaselineOsr
    TurbofanStaticAssert AssertEscapeAnalysisElided AssertPeeled AssertNotPeeled DisableEagerInlining DisableOptimizationFinalization FinalizeOptimization
    WaitForBackgroundOptimization SetAllocationTimeout SetForceSlowPath ScheduleGCInStackCheck CompleteInobjectSlackTracking ForceFlush
    OptimizeObjectForAddingMultipleProperties NotifyContextDisposed WasmTierUpFunction`.split(/\s+/));
  for (const name of `
    AbortJS ActiveTierIsMaglev ActiveTierIsSparkplug ActiveTierIsTurbofan AllocateHeapNumber AllocateHeapNumberWithValue Apply ArrayBufferDetach
    ArrayBufferDetachForceWasm ArrayBufferMaxByteLength ArrayBufferSetDetachKey ArrayIteratorProtector ArraySpeciesProtector AssertEscapeAnalysisElided
    AssertNotPeeled AssertPeeled AtomicsNumUnresolvedAsyncPromisesForTesting AtomicsNumWaitersForTesting BaselineOsr BigIntMaxBits BlockAt
    BuildRefTypeBitfield Call CheckIsOnCentralStack CheckProxyGetSetTrapResult ClearFunctionFeedback ClearMegamorphicStubCache CollectGarbage
    CompileBaseline CompleteInobjectSlackTracking ConstructConsString ConstructDouble ConstructInternalizedString ConstructSlicedString
    ConstructThinString ConsumeCodeCache CountUnoptimizedWasmToJSWrapper CreateAsyncFromSyncIterator CreateIterResultObject CreatePrivateNameSymbol
    CreatePrivateSymbol CurrentFrameIsTurbofan DebugCollectCoverage DebugCollectWasmCoverage DebugGetLoadedScriptIds DebugPrint DebugToggleBlockCoverage
    DebugTogglePreciseCoverage DebugTrace DebugTraceMinimal DefineObjectOwnProperty DeoptimizeFunction DeoptimizeNow DisableEagerInlining
    DisableOptimizationFinalization DisallowCodegenFromStrings DisallowWasmCodegen DisassembleFunction DoubleToStringWithRadix
    EnableCodeLoggingForTesting EnqueueMicrotask EnsureFeedbackVectorForFunction Equal EstimateCurrentMemoryConsumption ExhaustInterruptBudget
    FinalizeOptimization FlattenString FlushLiftoffCode Foo FooBar ForceFlush FreezeWasmLazyCompilation FunctionGetInferredName
    GenerateWasmCompilationHints GeneratorGetFunction GetAbstractModuleSource GetAndResetRuntimeCallStats GetBytecode GetCallable GetCodeCache
    GetFeedback GetFunctionForCurrentFrame GetGeneratorScopeCount GetGeneratorScopeDetails GetHoleNaN GetHoleNaNLower GetHoleNaNUpper
    GetInitializerFunction GetOptimizationStatus GetProperty GetUndefinedNaN GetUndetectable GetWasmExceptionTagId GetWasmExceptionValues
    GetWasmRecoveredTrapCount GetWeakCollectionSize GreaterThan GreaterThanOrEqual HandleDebuggerStatement HasCowElements HasDictionaryElements
    HasDoubleElements HasFastElements HasFastPackedElements HasFastProperties HasFixedFloat16Elements HasFixedFloat32Elements HasFixedFloat64Elements
    HasFixedInt16Elements HasFixedInt32Elements HasFixedInt8Elements HasFixedUint16Elements HasFixedUint32Elements HasFixedUint8ClampedElements
    HasFixedUint8Elements HasHoleyElements HasObjectElements HasOwnConstDataProperty HasPackedElements HasSloppyArgumentsElements HasSmiElements
    HasSmiOrObjectElements HasUnoptimizedWasmToJSWrapper HaveSameMap HeapObjectVerify ICsAreEnabled InLargeObjectSpace InstallBytecode InternalizeString
    InYoungGeneration Is64Bit IsArray IsAtomicsWaitAllowed IsBeingInterpreted IsConcatSpreadableProtector IsConcurrentRecompilationSupported
    IsDictPropertyConstTrackingEnabled IsDictPrototypesEnabled IsEfficiencyModeEnabled IsInPlaceInternalizableString IsInternalizedString
    IsInWritableSharedSpace IsJSReceiver IsLiftoffFunction IsMaglevEnabled IsSameHeapObject IsSharedString IsSmi IsSparkplugEnabled IsTurbofanEnabled
    IsTurboFanFunction IsUncompiledWasmFunction IsUndefinedDoubleEnabled IsWasmDebugFunction IsWasmPartialOOBWriteNoop IsWasmTieringPredictable
    IsWasmTrapHandlerEnabled IterableForEach LeakHole LessThan LessThanOrEqual MajorGCForCompilerTesting MapIteratorProtector MaxSmi
    NeverOptimizeFunction NewRegExpWithBacktrackLimit NoElementsProtector NormalizeElements NotEqual NotifyContextDisposed OptimizeFunctionOnNextCall
    OptimizeMaglevOnNextCall OptimizeObjectForAddingMultipleProperties OptimizeOsr PerformMicrotaskCheckpoint PrepareFunctionForOptimization
    PromiseSpeciesProtector ReferenceEqual RegexpHasBytecode RegexpHasNativeCode RegexpIsUnmodified RegexpQuickCheckRejects RegExpSpeciesProtector
    RegexpTypeTag Resume RunningInSimulator RuntimeEvaluateREPL ScheduleBreak ScheduleGCInStackCheck SerializeDeserializeNow SetAllocationTimeout
    SetAllowAtomicsWait SetBatterySaverMode SetDispatchTableGCInterval SetForceSlowPath SetGeneratorScopeVariableValue SetIteratorProtector
    SetKeyedProperty SetPriorityBestEffort SetPriorityUserBlocking SetWasmCompileControls SetWasmInstantiateControls SharedGC ShareObject
    SimulateNewspaceFull StoreInArrayLiteralIC_Slow StrictEqual StrictNotEqual StringAdd StringIsFlat StringIsOneByteRepresentation
    StringIteratorProtector StringLessThan StringMaxLength StringParseInt StringToCString StringUtf8Value StringWrapperToPrimitiveProtector
    SymbolIsPrivate SystemBreak TakeHeapSnapshot TerminateExecution ThrowStackOverflow ToBoolean ToFastProperties ToLength ToName ToNumber ToString
    TryMigrateInstance TurbofanStaticAssert TurboshaftFloat64Constant TurboshaftInt32Constant TypedArraySpeciesProtector Typeof VerifyGetJSBuiltinState
    VerifyType WaitForBackgroundOptimization WaitUntilBlocked WasmArray WasmCompiledExportWrappersCount WasmDeoptsExecutedCount
    WasmDeoptsExecutedForFunction WasmEnterDebugging WasmGenerateRandomModule WasmGenerateRandomRevecModule WasmGetNumberOfInstances WasmLeaveDebugging
    WasmNumCodeSpaces WasmStruct WasmSwitchToTheCentralStackCount WasmTierUpFunction WasmTriggerCodeGC WasmTriggerTierUpForTesting`.trim().split(/\s+/)) {
    global["$" + name] = global["$_" + name] = own[name] ?? (nothing.has(name) ? function () {} : function () { return V8_ONLY; });
  }
  global.print = sh.print;
  global.printErr = global.write = function () {};
  global.gc = function (o) { sh.gc(); if (o?.execution === "async") return Promise.resolve(); };
  global.quit = sh.quit;
  global.version = () => "0";
  global.load = global.read = undefined;
  global.load = (...names) => { for (const n of names) sh.run(n); };
  global.read = (n, as) => as === "binary" ? new Uint8Array(sh.read(n, 1)) : sh.read(n);
  global.readbuffer = (n) => sh.read(n, 1);
  global.arguments = [];
  global.console ??= { log: sh.print, error() {}, warn() {}, info() {}, debug() {}, assert() {}, time() {}, timeEnd() {}, trace() {}, table() {} };
  global.performance = {};
  // the time is a count, so that two runs print the same; but a program with workers waits for them by it
  let now = 0, real = false;
  Object.defineProperties(global.performance, { now: { value: () => (now = real ? Math.max(now, Date.now()) : now + 1), writable: true, configurable: true }, mark: { value: () => ({}), configurable: true },
    measure: { value: () => ({}), configurable: true } });
  global.d8 = { file: { execute: (n) => { sh.run(n); }, read: global.read, exists: (n) => { try { sh.read(n); return true; } catch { return false; } } },
    log: { getAndStop: () => "" }, terminate: () => sh.quit(0), terminateNow: () => sh.quit(0),
    promise: { setHooks() { throw new Error("no d8.promise"); } }, test: {}, dom: {}, wasm: {}, debugger: { enable() {}, disable() {} } };
  const timers = [];
  let ids = 0, time = 0;
  global.setTimeout = (f, ms = 0, ...a) => { timers.push({ id: ++ids, at: time + Math.max(+ms || 0, 0), f, a }); return ids; };
  global.clearTimeout = (id) => { const i = timers.findIndex((t) => t.id === id); if (i >= 0) timers.splice(i, 1); };
  sh.timer = function () {
    if (!timers.length) return heard();
    let k = 0;
    for (let i = 1; i < timers.length; i++) if (timers[i].at < timers[k].at) k = i;
    const [t] = timers.splice(k, 1);
    time = t.at;
    t.f(...t.a);
    return true;
  };
  const no = (what) => () => { throw new Error("no " + what); };
  let shared;
  global.Realm = { create: () => sh.realmNew(), createAllowCrossRealmAccess: () => sh.realmNew(), eval: (r, s) => sh.realmEval(r, s),
    global: (r) => sh.realmGlobal(r), current: () => sh.realmCurrent(), dispose() {}, owner: no("Realm.owner"), detachGlobal: no("Realm.detachGlobal"),
    navigate: no("Realm.navigate"), navigateSameOrigin: no("Realm.navigate"), switch: no("Realm.switch"),
    get shared() { const r = sh.realmGlobal(0); return r === global ? shared : r.Realm.shared; },
    set shared(v) { const r = sh.realmGlobal(0); if (r === global) shared = v; else r.Realm.shared = v; } };
  if (sh.module && global.WebAssembly) {
    // for tests/v8/wasm.py: note each good module's bytes, and go on as before
    const W = global.WebAssembly, valid = W.validate, slice = Uint8Array.prototype.slice;
    const note = (b) => {
      try {
        const u = ArrayBuffer.isView(b) ? new Uint8Array(b.buffer, b.byteOffset, b.byteLength) : new Uint8Array(b);
        if (valid(u)) sh.module(slice.call(u).buffer);
      } catch { /* not bytes: the call itself says so */ }
    };
    W.Module = new Proxy(W.Module, { construct(t, a, n) { note(a[0]); return Reflect.construct(t, a, n); } });
    for (const k of ["compile", "instantiate"])
      W[k] = new Proxy(W[k], { apply(t, me, a) { if (!(a[0] instanceof W.Module)) note(a[0]); return Reflect.apply(t, me, a); } });
  }
  global.testRunner = undefined;

  // Workers. The one who starts them asks for messages with getMessage, which waits, or gets them by onmessage.
  const workers = new Set();
  const heard = () => {
    let live = false;
    for (const w of workers) {
      if (typeof w.onmessage != "function") continue;
      const m = sh.workerGet(w.$id, false);
      if (m === undefined) workers.delete(w);
      else live = true;
      if (m) w.onmessage({ data: m[0] });
    }
    return live;
  };
  const post = (id, v, transfer) => {
    sh.workerPost(id, v);
    for (const b of transfer ?? []) if (b instanceof ArrayBuffer) sh.detach(b);
  };
  global.Worker = class Worker {
    onmessage = null;
    constructor(what, { type = "classic", arguments: args = [] } = {}) {
      if (typeof what != "function" && typeof what != "string") throw new Error("1st argument must be a string or a function");
      if (!["classic", "string", "function"].includes(type)) throw new Error("unsupported worker type");
      if ((type == "function") != (typeof what == "function")) throw new Error("Invalid argument");
      real = true;
      const id = sh.workerNew(type == "function" ? `(${what})(${args.map((a) => JSON.stringify(a)).join()})` : type == "string" ? what : sh.read(what));
      Object.defineProperty(this, "$id", { value: id });
      workers.add(this);
    }
    postMessage(v, transfer) { post(this.$id, v, transfer); }
    getMessage() { return sh.workerGet(this.$id, true)?.[0]; }
    terminate() { workers.delete(this); sh.workerEnd(this.$id, false); }
    terminateAndWait() { workers.delete(this); sh.workerEnd(this.$id, true); }
  };
  // in a Worker: its messages, as long as there is somebody to take them
  sh.serve = function () {
    if (timers.length) return sh.timer();
    if (typeof global.onmessage != "function") return false;
    const m = sh.workerGet(undefined, true);
    if (!m) return false;
    global.onmessage({ data: m[0] });
    return true;
  };
  if (sh.isWorker) {
    global.postMessage = (v, transfer) => post(undefined, v, transfer);
    global.close = () => sh.workerEnd(undefined, false);
    global.Worker = undefined;
  }
})(globalThis);
