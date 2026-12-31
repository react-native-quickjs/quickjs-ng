---
description: Every function and type of the TurboJS C API, in alphabetical order.
outline: [2, 2]
---

# Alphabetical index

Every function, macro and type in this reference. Use the search box to jump to a name directly.

## Functions

| Name | Summary |
|---|---|
| [`JS_AddDebugStops`](./debug-scripts#JS_AddDebugStops) | Adds stops to a remembered script that was compiled without a trace handler, by compiling its functions again. |
| [`JS_AddIntrinsicAToB`](./context#JS_AddIntrinsicAToB) | Adds `atob()` and `btoa()`, and `DOMException`, which they throw. |
| [`JS_AddIntrinsicBaseObjects`](./context#JS_AddIntrinsicBaseObjects) | Adds the core of the language, such as `Object`, `Function`, `Array`, `String`, `Number`, `Boolean`, `Symbol`, `Math`, `Reflect`, the error types, iterators and `BigInt`. |
| [`JS_AddIntrinsicBigInt`](./context#JS_AddIntrinsicBigInt) | Adds `BigInt`. |
| [`JS_AddIntrinsicDate`](./context#JS_AddIntrinsicDate) | Adds `Date`. |
| [`JS_AddIntrinsicDOMException`](./context#JS_AddIntrinsicDOMException) | Adds `DOMException`, which `JS_ThrowDOMException()` needs. |
| [`JS_AddIntrinsicEval`](./context#JS_AddIntrinsicEval) | Adds the compiler. |
| [`JS_AddIntrinsicJSON`](./context#JS_AddIntrinsicJSON) | Adds `JSON`. |
| [`JS_AddIntrinsicMapSet`](./context#JS_AddIntrinsicMapSet) | Adds `Map`, `Set`, `WeakMap` and `WeakSet`. |
| [`JS_AddIntrinsicPromise`](./context#JS_AddIntrinsicPromise) | Adds `Promise` and what async functions and generators need. |
| [`JS_AddIntrinsicProxy`](./context#JS_AddIntrinsicProxy) | Adds `Proxy`. |
| [`JS_AddIntrinsicRegExp`](./context#JS_AddIntrinsicRegExp) | Adds `RegExp` and its compiler. |
| [`JS_AddIntrinsicRegExpCompiler`](./context#JS_AddIntrinsicRegExpCompiler) | Adds the compiler for regular expressions, without the `RegExp` object. |
| [`JS_AddIntrinsicStructuredClone`](./context#JS_AddIntrinsicStructuredClone) | Adds `structuredClone()`, together with `DOMException`, `Map` and `Set` when they are missing. |
| [`JS_AddIntrinsicTypedArrays`](./context#JS_AddIntrinsicTypedArrays) | Adds `ArrayBuffer`, `SharedArrayBuffer`, the typed arrays, `DataView` and `Atomics`. |
| [`JS_AddIntrinsicWeakRef`](./context#JS_AddIntrinsicWeakRef) | Adds `WeakRef` and `FinalizationRegistry`. |
| [`JS_AddIntrinsicWebAssembly`](./context#JS_AddIntrinsicWebAssembly) | Adds `WebAssembly`. |
| [`JS_AddModuleExport`](./modules#JS_AddModuleExport) | Declares an export of a C module. |
| [`JS_AddModuleExportList`](./modules#JS_AddModuleExportList) | Declares an export for each entry of a property list. |
| [`JS_AddPerformance`](./context#JS_AddPerformance) | Adds the `performance` object. |
| [`JS_AddRuntimeFinalizer`](./runtime#JS_AddRuntimeFinalizer) | Registers a function that runs at the end of `JS_FreeRuntime()`. |
| [`JS_AdjustExternalMemory`](./embed/runtime#JS_AdjustExternalMemory) | Tells the collector of memory outside of the engine that objects keep alive, so that it runs in time. |
| [`JS_AtomicsTestWaiters`](./jit#JS_AtomicsTestWaiters) | Counts the threads that wait at an address with `Atomics.wait()`. |
| [`JS_AtomToCString`](./strings#JS_AtomToCString) | Returns the text of an atom as a C string. |
| [`JS_AtomToCStringLen`](./strings#JS_AtomToCStringLen) | Returns the text of an atom as a C string, with its length. |
| [`JS_AtomToString`](./strings#JS_AtomToString) | Returns the text of an atom. |
| [`JS_AtomToValue`](./strings#JS_AtomToValue) | Returns the string or symbol that an atom stands for. |
| [`JS_AwaitDebugActivation`](./debug-stack#JS_AwaitDebugActivation) | Marks the async function or generator of a frame, so that you know it again when it goes on. |
| [`JS_BigIntLow64`](./embed/values#JS_BigIntLow64) | Returns the lowest 64 bits of a BigInt. |
| [`JS_BigIntWordCount`](./embed/values#JS_BigIntWordCount) | Counts the 64-bit words that the absolute value of a BigInt needs. |
| [`JS_Call`](./functions#JS_Call) | Calls a function. |
| [`JS_CallConstructor`](./functions#JS_CallConstructor) | Calls a constructor, like `new func_obj(...)`. |
| [`JS_CallConstructor2`](./functions#JS_CallConstructor2) | Calls a constructor with another `new.target`, like `Reflect.construct(func_obj, args, new_target)`. |
| [`JS_CallFromHost`](./embed/functions#JS_CallFromHost) | Calls a function with arguments that are in the slots of the host. |
| [`js_calloc`](./memory#js_calloc) | Allocates an array, set to zero. |
| [`js_calloc_rt`](./memory#js_calloc_rt) | Allocates an array, set to zero. |
| [`JS_CancelTerminate`](./embed/runtime#JS_CancelTerminate) | Drops a request to end the program. |
| [`JS_CanRestartFrame`](./debug-stack#JS_CanRestartFrame) | Checks whether a frame can be started again. |
| [`JS_CaptureFrames`](./embed/jobs#JS_CaptureFrames) | Returns the current stack. |
| [`JS_CaptureStackTrace`](./embed/jobs#JS_CaptureStackTrace) | Gives an object a `stack` property, like `Error.captureStackTrace()`. |
| [`JS_ClearUncatchableError`](./errors#JS_ClearUncatchableError) | Makes an error catchable again. |
| [`JS_CompileFunctionWithParams`](./embed/scripts#JS_CompileFunctionWithParams) | Compiles the body of a function with the given parameters. |
| [`JS_CompileModule`](./embed/scripts#JS_CompileModule) | Compiles a module. |
| [`JS_CompileScript`](./embed/scripts#JS_CompileScript) | Compiles a script. |
| [`JS_ComputeMemoryUsage`](./memory#JS_ComputeMemoryUsage) | Counts what the memory of the runtime is used for. |
| [`JS_ConcatStrings`](./embed/values#JS_ConcatStrings) | Joins two strings. |
| [`JS_ConstructFromHost`](./embed/functions#JS_ConstructFromHost) | Calls a constructor with arguments that are in the slots of the host. |
| [`JS_ConvertDebugFormat`](./debug-inspect#JS_ConvertDebugFormat) | Converts a value as a format specifier of `console.log()` does. |
| [`JS_CountReachedZero`](./embed/#JS_CountReachedZero) | Hands over a value whose count has just reached zero. |
| [`JS_DefineLazyProperty`](./embed/values#JS_DefineLazyProperty) | Defines a property whose value is made when it is read for the first time. |
| [`JS_DefineNativeDataProperty`](./embed/values#JS_DefineNativeDataProperty) | Defines a property that looks like ordinary data to JavaScript, but calls your functions when it is read or written. |
| [`JS_DefineProperty`](./objects#JS_DefineProperty) | Defines a property and says exactly which parts of it change. |
| [`JS_DefinePropertyGetSet`](./objects#JS_DefinePropertyGetSet) | Defines a property with a getter and a setter. |
| [`JS_DefinePropertyValue`](./objects#JS_DefinePropertyValue) | Defines a property with a value. |
| [`JS_DefinePropertyValueStr`](./objects#JS_DefinePropertyValueStr) | Defines a property named by a C string, with a value. |
| [`JS_DefinePropertyValueUint32`](./objects#JS_DefinePropertyValueUint32) | Defines an element with a value. |
| [`JS_DefineRealProperty`](./embed/objects#JS_DefineRealProperty) | Works like `JS_DefineProperty()` without asking an interceptor. |
| [`JS_DeleteProperty`](./objects#JS_DeleteProperty) | Deletes a property, like `delete obj.name`. |
| [`JS_DeleteRealProperty`](./embed/objects#JS_DeleteRealProperty) | Deletes an own property without asking an interceptor. |
| [`JS_DetachArrayBuffer`](./buffers#JS_DetachArrayBuffer) | Detaches an `ArrayBuffer`. |
| [`JS_DetachGlobalObject`](./embed/runtime#JS_DetachGlobalObject) | Takes the global object away from a context, which gets an empty one. |
| [`JS_DetachWithKey`](./embed/buffers#JS_DetachWithKey) | Detaches a buffer. |
| [`JS_DetectModule`](./eval#JS_DetectModule) | Guesses whether a source is a module, by compiling it as one. |
| [`JS_DropDebugStops`](./debug-scripts#JS_DropDebugStops) | Takes the stops out of all remembered scripts of a context, so that the JIT can compile them again. |
| [`JS_DropPendingJobs`](./promises#JS_DropPendingJobs) | Throws all waiting jobs away, without running them. |
| [`JS_DumpMemoryUsage`](./memory#JS_DumpMemoryUsage) | Prints a report of memory use. |
| [`JS_DupAtom`](./strings#JS_DupAtom) | Takes another reference to an atom. |
| [`JS_DupAtomRT`](./strings#JS_DupAtomRT) | Takes another reference to an atom when you have no context at hand. |
| [`JS_DupContext`](./context#JS_DupContext) | Takes another reference to a context. |
| [`JS_DupValue`](./values#JS_DupValue) | Takes another reference to a value. |
| [`JS_DupValueRT`](./values#JS_DupValueRT) | Takes another reference to a value when you have no context at hand. |
| [`JS_DupWasmMemory`](./buffers#JS_DupWasmMemory) | Takes a reference to the memory of a shared `WebAssembly.Memory`. |
| [`JS_EndJob`](./embed/runtime#JS_EndJob) | Ends the current job. |
| [`JS_EndTermination`](./embed/runtime#JS_EndTermination) | Ends a termination when no JavaScript is left on the stack, so that new code can run. |
| [`JS_EnqueueCallback`](./embed/jobs#JS_EnqueueCallback) | Adds a call of a C function to a queue. |
| [`JS_EnqueueFunction`](./embed/jobs#JS_EnqueueFunction) | Adds a call of a JavaScript function to a queue. |
| [`JS_EnqueueJob`](./promises#JS_EnqueueJob) | Adds a job of your own to the queue. |
| [`JS_Eval`](./eval#JS_Eval) | Compiles and runs JavaScript source. |
| [`JS_Eval2`](./eval#JS_Eval2) | Works like `JS_Eval()` and takes its options in a structure, which adds the first line number. |
| [`JS_EvalFunction`](./eval#JS_EvalFunction) | Runs code that was compiled with `JS_EVAL_FLAG_COMPILE_ONLY` or loaded with `JS_ReadObject()`. |
| [`JS_EvalInDebugScope`](./debug-stack#JS_EvalInDebugScope) | Works like `JS_EvalInStackFrame()`, but sees only the scopes from one of them outwards. |
| [`JS_EvalInStackFrame`](./debug-stack#JS_EvalInStackFrame) | Evaluates an expression with the variables of a frame. |
| [`JS_EvalOwned`](./eval#JS_EvalOwned) | Works like `JS_Eval()` without copying the source. |
| [`JS_EvalThis`](./eval#JS_EvalThis) | Works like `JS_Eval()` with another value for `this`. |
| [`JS_EvalThis2`](./eval#JS_EvalThis2) | Works like `JS_EvalThis()` and takes its options in a structure. |
| [`JS_EvaluateModule`](./embed/scripts#JS_EvaluateModule) | Runs a linked module and all that it asks for. |
| [`JS_ExecutePendingJob`](./promises#JS_ExecutePendingJob) | Runs the next job. |
| [`JS_FinishDynamicImport`](./modules#JS_FinishDynamicImport) | Answers a dynamic import. |
| [`JS_FlatString`](./embed/values#JS_FlatString) | Gives direct access to the characters of a string. |
| [`js_free`](./memory#js_free) | Frees a block made by one of the allocator functions. |
| [`js_free_rt`](./memory#js_free_rt) | Frees a block made by one of the allocator functions. |
| [`JS_FreeAtom`](./strings#JS_FreeAtom) | Gives a reference to an atom back. |
| [`JS_FreeAtomRT`](./strings#JS_FreeAtomRT) | Gives a reference to an atom back when you have no context at hand. |
| [`JS_FreeAtoms`](./strings#JS_FreeAtoms) | Frees several atoms with one call. |
| [`JS_FreeAtomsRT`](./strings#JS_FreeAtomsRT) | Frees several atoms when you have no context at hand. |
| [`JS_FreeContext`](./context#JS_FreeContext) | Gives back a reference to a context. |
| [`JS_FreeCString`](./strings#JS_FreeCString) | Frees a string from `JS_ToCString()`, `JS_ToCStringLen()`, `JS_AtomToCString()` and the like. |
| [`JS_FreeCStringRT`](./strings#JS_FreeCStringRT) | Works like `JS_FreeCString()` when you have no context at hand. |
| [`JS_FreeCStringRT_UTF16`](./strings#JS_FreeCStringRT_UTF16) | Works like `JS_FreeCStringUTF16()` when you have no context at hand. |
| [`JS_FreeCStringUTF16`](./strings#JS_FreeCStringUTF16) | Frees a string from `JS_ToCStringUTF16()` or `JS_ToCStringLenUTF16()`. |
| [`JS_FreeDebugCoverage`](./profiling#JS_FreeDebugCoverage) | Frees a list from `JS_GetDebugCoverage()`. |
| [`JS_FreeDebugScopes`](./debug-stack#JS_FreeDebugScopes) | Frees a list from `JS_GetDebugScopes()`. |
| [`JS_FreeFrames`](./embed/jobs#JS_FreeFrames) | Frees a list from `JS_CaptureFrames()` or `JS_GetErrorFrames()`. |
| [`JS_FreeInspectText`](./profiling#JS_FreeInspectText) | Frees a text that one of the profile functions returned. |
| [`JS_FreeJobQueue`](./embed/jobs#JS_FreeJobQueue) | Frees a queue. |
| [`JS_FreeLocalVariables`](./debug-stack#JS_FreeLocalVariables) | Frees a list from `JS_GetLocalVariablesAtLevel()`. |
| [`JS_FreePropertyEnum`](./objects#JS_FreePropertyEnum) | Frees a list of names, with the atoms in it. |
| [`JS_FreeRuntime`](./runtime#JS_FreeRuntime) | Destroys a runtime and gives all its memory back. |
| [`JS_FreeValue`](./values#JS_FreeValue) | Gives a reference back. |
| [`JS_FreeValueRT`](./values#JS_FreeValueRT) | Gives a reference back when you have no context at hand, as in a finalizer. |
| [`JS_FreeValues`](./values#JS_FreeValues) | Frees several values with one call. |
| [`JS_FreeValuesRT`](./values#JS_FreeValuesRT) | Frees several values when you have no context at hand. |
| [`JS_FreeWasmMemory`](./buffers#JS_FreeWasmMemory) | Gives a reference from `JS_DupWasmMemory()` back. |
| [`JS_FreezeObject`](./objects#JS_FreezeObject) | Freezes an object, like `Object.freeze()` |
| [`JS_GetAllocationProfile`](./profiling#JS_GetAllocationProfile) | Returns what was recorded up to now. |
| [`JS_GetAnyOpaque`](./classes#JS_GetAnyOpaque) | Reads the C pointer of an object of any class. |
| [`JS_GetArrayBuffer`](./buffers#JS_GetArrayBuffer) | Returns the memory of a buffer. |
| [`JS_GetArrayBufferStore`](./embed/buffers#JS_GetArrayBufferStore) | Returns the store of a buffer. |
| [`JS_GetBigIntWords`](./embed/values#JS_GetBigIntWords) | Reads the sign and the absolute value of a BigInt. |
| [`JS_GetBoundTarget`](./embed/values#JS_GetBoundTarget) | Returns the function that a bound function calls. |
| [`JS_GetBufferInfo`](./embed/buffers#JS_GetBufferInfo) | Describes an `ArrayBuffer` or `SharedArrayBuffer`. |
| [`JS_GetClassID`](./classes#JS_GetClassID) | Returns the class of an object. |
| [`JS_GetClassName`](./classes#JS_GetClassName) | Returns the name of a class. |
| [`JS_GetClassProto`](./classes#JS_GetClassProto) | Returns the prototype set with `JS_SetClassProto()`. |
| [`JS_GetCompileMode`](./eval#JS_GetCompileMode) | Reads the mode set with `JS_SetCompileMode()`. |
| [`JS_GetConstructorName`](./embed/values#JS_GetConstructorName) | Returns the name of the class or function that an object was made with, as far as it is known without running code. |
| [`JS_GetContextHostSlot`](./embed/#JS_GetContextHostSlot) | Returns the slot of a context that is there for the host, such as for the object that stands for the context. |
| [`JS_GetContextOpaque`](./context#JS_GetContextOpaque) | Reads the pointer stored with `JS_SetContextOpaque()`. |
| [`JS_GetContinuationData`](./embed/jobs#JS_GetContinuationData) | Returns the value that goes along with promises. |
| [`JS_GetDebugAwaiter`](./debug-stack#JS_GetDebugAwaiter) | Finds the async function that waits for the one of a frame. |
| [`JS_GetDebugCatchPath`](./debug-hooks#JS_GetDebugCatchPath) | Lists the functions that an exception passes on its way to the one that takes it. |
| [`JS_GetDebugClassName`](./debug-inspect#JS_GetDebugClassName) | Returns the name of the function that made an object, as far as its prototypes tell. |
| [`JS_GetDebugCoverage`](./profiling#JS_GetDebugCoverage) | Returns the counts, by script and position. |
| [`JS_GetDebugDateISO`](./debug-inspect#JS_GetDebugDateISO) | Returns the text of a date as `toISOString()` gives it. |
| [`JS_GetDebugDateText`](./debug-inspect#JS_GetDebugDateText) | Returns the text of a date as `toString()` gives it. |
| [`JS_GetDebugEntries`](./debug-inspect#JS_GetDebugEntries) | Returns the entries of a collection, or what is left for its iterator. |
| [`JS_GetDebugFrameName`](./debug-stack#JS_GetDebugFrameName) | Returns the name to show for a frame |
| [`JS_GetDebugFunctionText`](./debug-inspect#JS_GetDebugFunctionText) | Returns the source text of a function. |
| [`JS_GetDebugInternals`](./debug-inspect#JS_GetDebugInternals) | Returns the internal slots of an object, such as `[[PromiseState]]`. |
| [`JS_GetDebugKind`](./debug-inspect#JS_GetDebugKind) | Tells which kind of object a value is, for kinds that have no function of their own such as `JS_IsMap()`. |
| [`JS_GetDebugLiveScripts`](./debug-scripts#JS_GetDebugLiveScripts) | Finds the scripts that still have functions. |
| [`JS_GetDebugLocation`](./debug-inspect#JS_GetDebugLocation) | Finds where a function is written, or where a generator waits. |
| [`JS_GetDebugPrivates`](./debug-inspect#JS_GetDebugPrivates) | Returns the private members of an object. |
| [`JS_GetDebugRegExpText`](./debug-inspect#JS_GetDebugRegExpText) | Returns the text of a regular expression, as `/source/flags`. |
| [`JS_GetDebugReturnValue`](./debug-hooks#JS_GetDebugReturnValue) | Returns what a function is about to return. |
| [`JS_GetDebugScopes`](./debug-stack#JS_GetDebugScopes) | Lists the scopes that are visible in a frame or in a function, from the inside out. |
| [`JS_GetDebugStackPlace`](./debug-scripts#JS_GetDebugStackPlace) | Converts a position in a file to the one that stack traces show. |
| [`JS_GetDebugStops`](./debug-scripts#JS_GetDebugStops) | Lists the places in a script where the program can stop, in the order of the text. |
| [`JS_GetDebugTarget`](./debug-inspect#JS_GetDebugTarget) | Follows bound functions to the function they call in the end. |
| [`JS_GetDebugThis`](./debug-stack#JS_GetDebugThis) | Returns the value of `this` in a frame. |
| [`JS_GetDebugWasmType`](./debug-inspect#JS_GetDebugWasmType) | Returns the WebAssembly type of a value that a scope or an evaluation in a WebAssembly frame gave. |
| [`JS_GetDumpFlags`](./runtime#JS_GetDumpFlags) | Reads the flags set with `JS_SetDumpFlags()`. |
| [`JS_GetErrorFrames`](./embed/jobs#JS_GetErrorFrames) | Returns the stack that was kept when an error was made. |
| [`JS_GetException`](./errors#JS_GetException) | Takes the pending error, so that nothing is pending any more. |
| [`JS_GetFrameInfoAtLevel`](./debug-stack#JS_GetFrameInfoAtLevel) | Describes a frame. |
| [`JS_GetFunctionPlace`](./embed/values#JS_GetFunctionPlace) | Finds where a function starts in its script. |
| [`JS_GetFunctionProto`](./context#JS_GetFunctionProto) | Returns `Function.prototype` of the context. |
| [`JS_GetGCPacingCap`](./memory#JS_GetGCPacingCap) | Reads the value set with `JS_SetGCPacingCap()`. |
| [`JS_GetGCThreshold`](./memory#JS_GetGCThreshold) | Reads how much memory may be in use before a collection starts by itself. |
| [`JS_GetGlobalLexicalNames`](./debug-stack#JS_GetGlobalLexicalNames) | Lists the names that `let`, `const` and `class` declare at the top level of scripts. |
| [`JS_GetGlobalObject`](./context#JS_GetGlobalObject) | Returns the global object, `globalThis` in JavaScript. |
| [`JS_GetHeapObjectById`](./profiling#JS_GetHeapObjectById) | Finds an object by its number. |
| [`JS_GetHeapObjectId`](./profiling#JS_GetHeapObjectId) | Returns the number that a value has in snapshots. |
| [`JS_GetHostState`](./embed/#JS_GetHostState) | Returns the host state of a runtime. |
| [`JS_GetIdentityHash`](./embed/values#JS_GetIdentityHash) | Returns a number for hash tables of the host. |
| [`JS_GetImportMeta`](./modules#JS_GetImportMeta) | Returns the `import.meta` object of a module. |
| [`JS_GetJITBuildID`](./jit#JS_GetJITBuildID) | Returns the build ID that the engine was built with, as set with `QJS_JIT_BUILD_ID`. |
| [`JS_GetJITMode`](./jit#JS_GetJITMode) | Reads the mode, or why the runtime has no JIT. |
| [`JS_GetJITUnitState`](./jit#JS_GetJITUnitState) | Tells whether the unit that is linked into the program is used. |
| [`JS_GetKind`](./embed/values#JS_GetKind) | Tells what kind of object a value is. |
| [`JS_GetLength`](./objects#JS_GetLength) | Reads the `length` property and converts it to an integer. |
| [`JS_GetLocalVariablesAtLevel`](./debug-stack#JS_GetLocalVariablesAtLevel) | Lists the variables of a frame |
| [`JS_GetMallocSize`](./memory#JS_GetMallocSize) | Returns how much memory the runtime has allocated. |
| [`JS_GetModuleError`](./embed/scripts#JS_GetModuleError) | Returns the error that a module threw. |
| [`JS_GetModuleName`](./modules#JS_GetModuleName) | Returns the full name of a module. |
| [`JS_GetModuleNamespace`](./modules#JS_GetModuleNamespace) | Returns the namespace of a module, the object that `import * as ns` gives. |
| [`JS_GetModulePrivateValue`](./modules#JS_GetModulePrivateValue) | Returns the value set with `JS_SetModulePrivateValue()`. |
| [`JS_GetModuleRequest`](./embed/scripts#JS_GetModuleRequest) | Returns one of the requests of a module. |
| [`JS_GetModuleStatus`](./embed/scripts#JS_GetModuleStatus) | Tells how far a module is. |
| [`JS_GetObjectContext`](./embed/values#JS_GetObjectContext) | Finds the context whose function made an object. |
| [`JS_GetOpaque`](./classes#JS_GetOpaque) | Reads the C pointer of an object. |
| [`JS_GetOpaque2`](./classes#JS_GetOpaque2) | Reads the C pointer of an object and throws when there is none. |
| [`JS_GetOwnProperty`](./objects#JS_GetOwnProperty) | Describes an own property, like `Object.getOwnPropertyDescriptor()`. |
| [`JS_GetOwnPropertyNames`](./objects#JS_GetOwnPropertyNames) | Lists the names of the own properties of an object. |
| [`JS_GetPendingJobContext`](./promises#JS_GetPendingJobContext) | Returns the context of the next job. |
| [`JS_GetProperty`](./objects#JS_GetProperty) | Reads the property named by an atom. |
| [`JS_GetPropertyInt64`](./objects#JS_GetPropertyInt64) | Reads an element by an index of 64 bits. |
| [`JS_GetPropertyStr`](./objects#JS_GetPropertyStr) | Reads the property named by a C string. |
| [`JS_GetPropertyUint32`](./objects#JS_GetPropertyUint32) | Reads an element by its index. |
| [`JS_GetPropertyValue`](./objects#JS_GetPropertyValue) | Reads the property named by a value, like `this_obj[prop]`. |
| [`JS_GetPrototype`](./objects#JS_GetPrototype) | Returns the prototype of a value, like `Object.getPrototypeOf()`. |
| [`JS_GetProxyHandler`](./objects#JS_GetProxyHandler) | Returns the object with the traps of a proxy. |
| [`JS_GetProxyTarget`](./objects#JS_GetProxyTarget) | Returns the object behind a proxy, which can be a proxy again. |
| [`JS_GetRealOwnProperty`](./embed/objects#JS_GetRealOwnProperty) | Describes an own property without asking an interceptor. |
| [`JS_GetRealProperty`](./embed/objects#JS_GetRealProperty) | Reads a property of an object or its prototypes without asking any interceptor. |
| [`JS_GetRuntime`](./context#JS_GetRuntime) | Returns the runtime that a context belongs to. |
| [`JS_GetRuntimeOpaque`](./runtime#JS_GetRuntimeOpaque) | Reads the pointer stored with `JS_SetRuntimeOpaque()`. |
| [`JS_GetScriptInfo`](./embed/scripts#JS_GetScriptInfo) | Finds the script that a value belongs to. |
| [`JS_GetScriptInfoById`](./embed/scripts#JS_GetScriptInfoById) | Finds a script by its number. |
| [`JS_GetScriptOrModuleName`](./modules#JS_GetScriptOrModuleName) | Returns the file name of the code that is running. |
| [`JS_GetScriptSource`](./embed/scripts#JS_GetScriptSource) | Returns the source of a script. |
| [`JS_GetStackDepth`](./debug-stack#JS_GetStackDepth) | Counts the frames on the stack. |
| [`JS_GetStalledAwaits`](./embed/scripts#JS_GetStalledAwaits) | Finds the modules whose top-level `await` never ended, to explain why a program did nothing. |
| [`JS_GetSymbolDescription`](./embed/values#JS_GetSymbolDescription) | Returns the description of a symbol. |
| [`JS_GetThrowPlace`](./embed/jobs#JS_GetThrowPlace) | Finds where a value was thrown, also after `JS_GetException()` took it. |
| [`JS_GetTypedArrayBuffer`](./buffers#JS_GetTypedArrayBuffer) | Returns the buffer behind a typed array and the part of it that the array covers. |
| [`JS_GetTypedArrayType`](./buffers#JS_GetTypedArrayType) | Returns the type of a typed array. |
| [`JS_GetUint8Array`](./buffers#JS_GetUint8Array) | Returns the memory that a `Uint8Array` covers. |
| [`JS_GetVersion`](./runtime#JS_GetVersion) | Returns the version of the engine. |
| [`JS_GetViewInfo`](./embed/buffers#JS_GetViewInfo) | Describes a typed array or `DataView`. |
| [`JS_GetWasmMemoryInfo`](./embed/buffers#JS_GetWasmMemoryInfo) | Describes a `WebAssembly.Memory` object. |
| [`JS_GetWasmModule`](./embed/buffers#JS_GetWasmModule) | Returns the module behind a `WebAssembly.Module` object. |
| [`JS_GetWasmUnitState`](./wasm#JS_GetWasmUnitState) | Tells whether WebAssembly code that was compiled ahead of time and linked into the program is used. |
| [`JS_GetWellKnownSymbol`](./embed/values#JS_GetWellKnownSymbol) | Returns a symbol of the language, such as `Symbol.iterator`. |
| [`JS_HandleWasmSignal`](./wasm#JS_HandleWasmSignal) | Lets the engine handle a signal that a handler of your own has caught. |
| [`JS_HasException`](./errors#JS_HasException) | Checks whether an error is pending, without taking it. |
| [`JS_HasPendingGC`](./memory#JS_HasPendingGC) | Checks whether a deferred collection is waiting. |
| [`JS_HasProperty`](./objects#JS_HasProperty) | Checks whether an object or one of its prototypes has a property, like `prop in obj`. |
| [`JS_HeapSnapshotHold`](./profiling#JS_HeapSnapshotHold) | Tells a snapshot that the host keeps a value alive. |
| [`JS_HideFromStacks`](./functions#JS_HideFromStacks) | Leaves a native function out of stack traces that are written in the format of V8. |
| [`JS_HoldDebugStack`](./debug-stack#JS_HoldDebugStack) | Makes it cheap to read many frames of a deep stack one after the other. |
| [`JS_HurryDebugInterrupt`](./debug-hooks#JS_HurryDebugInterrupt) | Works like `JS_RequestDebugInterrupt()`, but the program looks for the request at its next call or loop turn. |
| [`js_init_module_bjson`](./libc#js_init_module_bjson) | Adds the module that reads and writes values in the binary format of `JS_WriteObject()`. |
| [`js_init_module_os`](./libc#js_init_module_os) | Adds the module with processes, signals, timers and workers. |
| [`js_init_module_std`](./libc#js_init_module_std) | Adds the module with files, environment variables and formatted output. |
| [`JS_InstallWasmSignalHandler`](./wasm#JS_InstallWasmSignalHandler) | Puts the handler of the engine in front of all others. |
| [`JS_InternString`](./embed/values#JS_InternString) | Returns the one string that stands for a text, so that its atom is found quickly with `qjs_atom_of()`. |
| [`JS_Invoke`](./functions#JS_Invoke) | Calls a method, like `this_val.name(...)`. |
| [`JS_IsArray`](./objects#JS_IsArray) | Checks whether a value is an array. |
| [`JS_IsArrayBuffer`](./buffers#JS_IsArrayBuffer) | Checks whether a value is an `ArrayBuffer`. |
| [`JS_IsAsyncFunction`](./functions#JS_IsAsyncFunction) | Checks whether a value is an async function. |
| [`JS_IsBigInt`](./values#JS_IsBigInt) | Checks whether a value is a BigInt. |
| [`JS_IsBool`](./values#JS_IsBool) | Checks whether a value is a boolean. |
| [`JS_IsConstructor`](./functions#JS_IsConstructor) | Checks whether a value can be called with `new`. |
| [`JS_IsDataView`](./buffers#JS_IsDataView) | Checks whether a value is a `DataView`. |
| [`JS_IsDate`](./objects#JS_IsDate) | Checks whether a value is a `Date`. |
| [`JS_IsDebugBuiltin`](./debug-inspect#JS_IsDebugBuiltin) | Checks whether a function is part of the engine or written in C. |
| [`JS_IsDebugUnavailable`](./debug-stack#JS_IsDebugUnavailable) | Checks whether a variable has no value yet. |
| [`JS_IsDenseArray`](./embed/values#JS_IsDenseArray) | Checks whether a value is an array with a plain value at each index, so without holes and getters. |
| [`JS_IsEqual`](./values#JS_IsEqual) | Compares two values like `==`. |
| [`JS_IsError`](./errors#JS_IsError) | Checks whether a value is an error object, of any of the error types. |
| [`JS_IsException`](./values#JS_IsException) | Checks whether a function that returns a value has failed. |
| [`JS_IsExtensible`](./objects#JS_IsExtensible) | Checks whether properties can be added to an object. |
| [`JS_IsFunction`](./functions#JS_IsFunction) | Checks whether a value can be called. |
| [`JS_IsImmutableArrayBuffer`](./buffers#JS_IsImmutableArrayBuffer) | Checks whether an `ArrayBuffer` is immutable. |
| [`JS_IsInstanceOf`](./objects#JS_IsInstanceOf) | Checks whether a value is an instance of a class, like `val instanceof obj`. |
| [`JS_IsJobPending`](./promises#JS_IsJobPending) | Checks whether a job is waiting. |
| [`JS_IsLiveObject`](./memory#JS_IsLiveObject) | Checks whether an object can still be used. |
| [`JS_IsMap`](./objects#JS_IsMap) | Checks whether a value is a `Map`. |
| [`JS_IsModule`](./values#JS_IsModule) | Checks whether a value is a compiled module, as `JS_Eval()` returns for `JS_EVAL_TYPE_MODULE` with `JS_EVAL_FLAG_COMPILE_ONLY`. |
| [`JS_IsNull`](./values#JS_IsNull) | Checks whether a value is `null`. |
| [`JS_IsNumber`](./values#JS_IsNumber) | Checks whether a value is a number. |
| [`JS_IsObject`](./values#JS_IsObject) | Checks whether a value is an object. |
| [`JS_IsPrivateSymbol`](./embed/values#JS_IsPrivateSymbol) | Checks whether a value is a private symbol. |
| [`JS_IsPromise`](./promises#JS_IsPromise) | Checks whether a value is a promise. |
| [`JS_IsProxy`](./objects#JS_IsProxy) | Checks whether a value is a proxy. |
| [`JS_IsRegExp`](./objects#JS_IsRegExp) | Checks whether a value is a `RegExp`. |
| [`JS_IsRegisteredClass`](./classes#JS_IsRegisteredClass) | Checks whether a class is registered with a runtime. |
| [`JS_IsSameValue`](./values#JS_IsSameValue) | Compares two values like `Object.is()` |
| [`JS_IsSameValueZero`](./values#JS_IsSameValueZero) | Compares two values as `Map` and `Set` do |
| [`JS_IsSet`](./objects#JS_IsSet) | Checks whether a value is a `Set`. |
| [`JS_IsStrictEqual`](./values#JS_IsStrictEqual) | Compares two values like `===`. |
| [`JS_IsString`](./values#JS_IsString) | Checks whether a value is a string. |
| [`JS_IsSymbol`](./values#JS_IsSymbol) | Checks whether a value is a symbol. |
| [`JS_IsTerminating`](./embed/runtime#JS_IsTerminating) | Checks whether the program is being ended. |
| [`JS_IsUncatchableError`](./errors#JS_IsUncatchableError) | Checks whether an error cannot be caught. |
| [`JS_IsUndefined`](./values#JS_IsUndefined) | Checks whether a value is `undefined`. |
| [`JS_IsUninitialized`](./values#JS_IsUninitialized) | Checks for `JS_UNINITIALIZED`, which stands for a variable that has no value yet. |
| [`JS_IsViewLengthTracking`](./embed/buffers#JS_IsViewLengthTracking) | Checks whether the length of a view follows its buffer. |
| [`JS_IsWeakMap`](./objects#JS_IsWeakMap) | Checks whether a value is a `WeakMap`. |
| [`JS_IsWeakRef`](./objects#JS_IsWeakRef) | Checks whether a value is a `WeakRef`. |
| [`JS_IsWeakSet`](./objects#JS_IsWeakSet) | Checks whether a value is a `WeakSet`. |
| [`JS_JITIsRunning`](./embed/runtime#JS_JITIsRunning) | Checks whether the JIT compiles code. |
| [`JS_JITTestFunction`](./jit#JS_JITTestFunction) | Compiles a function when the test says so, without waiting for it to be hot. |
| [`JS_JSONStringify`](./objects#JS_JSONStringify) | Converts a value to JSON text, like `JSON.stringify()`. |
| [`JS_KeepScripts`](./debug-scripts#JS_KeepScripts) | Makes the runtime remember its scripts with their text, so that a debugger can attach at any time. |
| [`JS_KeepSignalHandlers`](./embed/runtime#JS_KeepSignalHandlers) | Stops the engine from installing handlers for `SIGSEGV` and `SIGBUS`. |
| [`JS_KeepsScripts`](./debug-scripts#JS_KeepsScripts) | Checks whether scripts are remembered. |
| [`JS_KeyToAtom`](./embed/values#JS_KeyToAtom) | Returns the atom for any property key |
| [`JS_LinkModule`](./embed/scripts#JS_LinkModule) | Connects a module and all that it asks for. |
| [`JS_ListKeptScripts`](./debug-scripts#JS_ListKeptScripts) | Tells of the remembered scripts of a context, in their order, and of its WebAssembly modules that no handler has heard of. |
| [`js_load_file`](./libc#js_load_file) | Reads a whole file and adds a terminating zero, which `JS_Eval()` needs. |
| [`JS_LoadJITCode`](./jit#JS_LoadJITCode) | Runs with the code in a file and without the compiler, and notes what the code lacks. |
| [`JS_LoadModule`](./modules#JS_LoadModule) | Loads and runs a module, like `import(filename)`. |
| [`js_malloc`](./memory#js_malloc) | Allocates memory. |
| [`js_malloc_rt`](./memory#js_malloc_rt) | Allocates memory. |
| [`js_malloc_usable_size`](./memory#js_malloc_usable_size) | Returns how large a block really is, which can be more than was asked for. |
| [`js_malloc_usable_size_rt`](./memory#js_malloc_usable_size_rt) | Returns how large a block really is, which can be more than was asked for. |
| [`js_mallocz`](./memory#js_mallocz) | Allocates memory, set to zero. |
| [`js_mallocz_rt`](./memory#js_mallocz_rt) | Allocates memory, set to zero. |
| [`JS_MarkContext`](./embed/runtime#JS_MarkContext) | Reports a context that a host object holds a reference to. |
| [`JS_MarkValue`](./memory#JS_MarkValue) | Tells the collector about a value that a native object holds. |
| [`JS_MKPTR`](./values#JS_MKPTR) | Builds a value from a tag and an address. |
| [`JS_MKVAL`](./values#JS_MKVAL) | Builds a value from a tag and a 32-bit integer. |
| [`js_module_check_attributes`](./libc#js_module_check_attributes) | Accepts the import attribute `type` and refuses all others. |
| [`js_module_load`](./libc#js_module_load) | Works like `js_module_loader()` with a function of your own that reads the files. |
| [`js_module_loader`](./libc#js_module_loader) | Loads modules from files |
| [`js_module_set_import_meta`](./libc#js_module_set_import_meta) | Sets `import.meta.url` and `import.meta.main` of a module. |
| [`JS_ModuleGraphIsAsync`](./embed/scripts#JS_ModuleGraphIsAsync) | Checks whether a module or any that it asks for has an `await` at the top level. |
| [`JS_ModuleHasTopLevelAwait`](./embed/scripts#JS_ModuleHasTopLevelAwait) | Checks whether a module itself has an `await` at the top level. |
| [`JS_ModuleOffsetToPlace`](./embed/scripts#JS_ModuleOffsetToPlace) | Converts an offset in the source of a module to a line and a column. |
| [`JS_ModuleRequestCount`](./embed/scripts#JS_ModuleRequestCount) | Counts the modules that a module asks for. |
| [`JS_NewArray`](./objects#JS_NewArray) | Makes an empty array. |
| [`JS_NewArrayBuffer`](./buffers#JS_NewArrayBuffer) | Makes an `ArrayBuffer` or `SharedArrayBuffer` over memory of your own, without copying it. |
| [`JS_NewArrayBufferCopy`](./buffers#JS_NewArrayBufferCopy) | Makes an `ArrayBuffer` with a copy of your data. |
| [`JS_NewArrayBufferFromStore`](./embed/buffers#JS_NewArrayBufferFromStore) | Creates a buffer that uses a store. |
| [`JS_NewArrayFrom`](./objects#JS_NewArrayFrom) | Makes an array from a list of values. |
| [`JS_NewAtom`](./strings#JS_NewAtom) | Returns the atom of a name. |
| [`JS_NewAtomLen`](./strings#JS_NewAtomLen) | Returns the atom of a name of a given length. |
| [`JS_NewAtomString`](./strings#JS_NewAtomString) | Makes a string that is shared by everyone who asks for the same text. |
| [`JS_NewAtomUInt32`](./strings#JS_NewAtomUInt32) | Returns the atom of an array index. |
| [`JS_NewBigInt64`](./values#JS_NewBigInt64) | Makes a BigInt from a 64-bit integer. |
| [`JS_NewBigIntWords`](./embed/values#JS_NewBigIntWords) | Creates a BigInt from its sign and its absolute value. |
| [`JS_NewBigUint64`](./values#JS_NewBigUint64) | Makes a BigInt from an unsigned 64-bit integer. |
| [`JS_NewBool`](./values#JS_NewBool) | Makes a boolean. |
| [`JS_NewCatchOffset`](./values#JS_NewCatchOffset) | Makes a value that the interpreter uses for `catch` blocks. |
| [`JS_NewCClosure`](./functions#JS_NewCClosure) | Makes a function that keeps a C pointer. |
| [`JS_NewCFunction`](./functions#JS_NewCFunction) | Makes a JavaScript function from a C function. |
| [`JS_NewCFunction2`](./functions#JS_NewCFunction2) | Makes a JavaScript function and chooses the kind of the C function. |
| [`JS_NewCFunction3`](./functions#JS_NewCFunction3) | Works like `JS_NewCFunction2()`, and also sets the prototype and reserves room for properties. |
| [`JS_NewCFunctionData`](./functions#JS_NewCFunctionData) | Makes a function that keeps JavaScript values. |
| [`JS_NewCFunctionData2`](./functions#JS_NewCFunctionData2) | Makes a named function that keeps JavaScript values. |
| [`JS_NewCFunctionMagic`](./functions#JS_NewCFunctionMagic) | Makes a JavaScript function from a C function that takes a `magic` number. |
| [`JS_NewClass`](./classes#JS_NewClass) | Registers a class with a runtime. |
| [`JS_NewClassID`](./classes#JS_NewClassID) | Gives a class its number. |
| [`JS_NewCModule`](./modules#JS_NewCModule) | Makes a module in C. |
| [`JS_NewContext`](./context#JS_NewContext) | Creates a context with all standard built-in objects, and `WebAssembly` in builds that have it. |
| [`JS_NewContextRaw`](./context#JS_NewContextRaw) | Creates a context without built-in objects. |
| [`JS_NewContextReusingGlobal`](./embed/runtime#JS_NewContextReusingGlobal) | Creates a context with a global object that was used before, as a browser does when a window goes to another page. |
| [`JS_NewContextWithGlobal`](./embed/runtime#JS_NewContextWithGlobal) | Creates a context whose global object is made from a template. |
| [`JS_NewDate`](./objects#JS_NewDate) | Makes a `Date`. |
| [`JS_NewError`](./errors#JS_NewError) | Makes an `Error` without a message. |
| [`JS_NewFieldGetter`](./functions#JS_NewFieldGetter) | Makes a getter that reads a field of the C structure behind an object. |
| [`JS_NewFloat64`](./values#JS_NewFloat64) | Makes a number from a double and always stores it as one. |
| [`JS_NewHostData`](./embed/objects#JS_NewHostData) | Creates a small object that carries one pointer. |
| [`JS_NewHostFunction`](./embed/functions#JS_NewHostFunction) | Creates a function. |
| [`JS_NewHostObject`](./embed/objects#JS_NewHostObject) | Creates an object with internal fields. |
| [`JS_NewInt32`](./values#JS_NewInt32) | Makes a number from a 32-bit integer. |
| [`JS_NewInt64`](./values#JS_NewInt64) | Makes a number from a 64-bit integer. |
| [`JS_NewInternalError`](./errors#JS_NewInternalError) | Makes an `InternalError`. |
| [`JS_NewJobQueue`](./embed/jobs#JS_NewJobQueue) | Creates another queue. |
| [`JS_NewNumber`](./values#JS_NewNumber) | Makes a number from a double and stores it as an integer when it is one, which is faster to work with later. |
| [`JS_NewObject`](./objects#JS_NewObject) | Makes an empty object, like `{}`. |
| [`JS_NewObjectClass`](./objects#JS_NewObjectClass) | Makes an object of a [class](./classes). |
| [`JS_NewObjectFrom`](./objects#JS_NewObjectFrom) | Makes an object with the given properties. |
| [`JS_NewObjectFromStr`](./objects#JS_NewObjectFromStr) | Makes an object with the given properties, named with C strings. |
| [`JS_NewObjectProto`](./objects#JS_NewObjectProto) | Makes an empty object with a prototype of your choice, like `Object.create(proto)`. |
| [`JS_NewObjectProtoClass`](./objects#JS_NewObjectProtoClass) | Makes an object of a [class](./classes) with a prototype of your choice. |
| [`JS_NewPendingPromise`](./embed/jobs#JS_NewPendingPromise) | Creates a promise that the host settles with `JS_SettlePromise()`. |
| [`JS_NewPlainError`](./errors#JS_NewPlainError) | Makes an `Error` with a message. |
| [`JS_NewPrivateSymbol`](./strings#JS_NewPrivateSymbol) | Makes a symbol that scripts cannot get hold of. |
| [`JS_NewPromiseCapability`](./promises#JS_NewPromiseCapability) | Makes a pending promise with the functions that settle it, like `Promise.withResolvers()`. |
| [`JS_NewProxy`](./objects#JS_NewProxy) | Makes a proxy, like `new Proxy(target, handler)`. |
| [`JS_NewRangeError`](./errors#JS_NewRangeError) | Makes a `RangeError`. |
| [`JS_NewReferenceError`](./errors#JS_NewReferenceError) | Makes a `ReferenceError`. |
| [`JS_NewRuntime`](./runtime#JS_NewRuntime) | Creates a runtime that takes its memory from the C allocator. |
| [`JS_NewRuntime2`](./runtime#JS_NewRuntime2) | Creates a runtime that takes its memory from your own allocator. |
| [`JS_NewSettledPromise`](./promises#JS_NewSettledPromise) | Makes a promise that is settled already, like `Promise.resolve()` and `Promise.reject()`. |
| [`JS_NewStore`](./embed/buffers#JS_NewStore) | Creates a store for memory that you have. |
| [`JS_NewStringExternal`](./strings#JS_NewStringExternal) | Makes a string whose text stays in memory of your own. |
| [`JS_NewString`](./strings#JS_NewString) | Makes a string from a C string. |
| [`JS_NewStringLatin1`](./embed/values#JS_NewStringLatin1) | Creates a string from Latin-1 text. |
| [`JS_NewStringLen`](./strings#JS_NewStringLen) | Makes a string from UTF-8 text of a given length. |
| [`JS_NewStringUninitialized`](./embed/values#JS_NewStringUninitialized) | Creates a string whose characters you fill in. |
| [`JS_NewStringUTF16`](./strings#JS_NewStringUTF16) | Makes a string from UTF-16 text. |
| [`JS_NewSymbol`](./strings#JS_NewSymbol) | Makes a symbol. |
| [`JS_NewSymbolValue`](./embed/values#JS_NewSymbolValue) | Creates a symbol. |
| [`JS_NewSyntaxError`](./errors#JS_NewSyntaxError) | Makes a `SyntaxError`. |
| [`JS_NewSyntheticModule`](./embed/scripts#JS_NewSyntheticModule) | Creates a module whose exports are set from C. |
| [`JS_NewTrackingView`](./embed/buffers#JS_NewTrackingView) | Creates a view whose length follows its resizable buffer. |
| [`JS_NewTypedArray`](./buffers#JS_NewTypedArray) | Makes a typed array of any type, with the arguments that its constructor takes. |
| [`JS_NewTypedArrayView`](./embed/buffers#JS_NewTypedArrayView) | Creates a typed array or `DataView` on a buffer. |
| [`JS_NewTypeError`](./errors#JS_NewTypeError) | Makes a `TypeError`. |
| [`JS_NewUint32`](./values#JS_NewUint32) | Makes a number from an unsigned 32-bit integer. |
| [`JS_NewUint64`](./values#JS_NewUint64) | Makes a number from an unsigned 64-bit integer. |
| [`JS_NewUint8Array`](./buffers#JS_NewUint8Array) | Makes a `Uint8Array` over memory of your own, without copying it. |
| [`JS_NewUint8ArrayCopy`](./buffers#JS_NewUint8ArrayCopy) | Makes a `Uint8Array` with a copy of your data. |
| [`JS_NewWasmMemoryObject`](./embed/buffers#JS_NewWasmMemoryObject) | Creates a `WebAssembly.Memory` object for a shared memory, such as one from another thread. |
| [`JS_NewWasmModuleObject`](./embed/buffers#JS_NewWasmModuleObject) | Creates a `WebAssembly.Module` object, also in another runtime. |
| [`JS_NextAsyncWait`](./promises#JS_NextAsyncWait) | Returns when `JS_SettleAsyncWaits()` has something to do. |
| [`JS_ParseJSONText`](./objects#JS_ParseJSONText) | Parses the JSON text in a string value, without copying it. |
| [`JS_ParseJSON`](./objects#JS_ParseJSON) | Parses JSON text. |
| [`JS_PreventExtensions`](./objects#JS_PreventExtensions) | Stops new properties from being added to an object. |
| [`JS_PreviewEntries`](./embed/values#JS_PreviewEntries) | Returns what is in a `Map`, `Set`, `WeakMap` or `WeakSet`, or what is left for an iterator of a `Map` or `Set`. |
| [`JS_PromiseHasHandler`](./embed/values#JS_PromiseHasHandler) | Checks whether something handles a promise, such as `then()` or `await`. |
| [`JS_PromiseMarkAsHandled`](./promises#JS_PromiseMarkAsHandled) | Marks a promise as handled, so that its rejection is not reported. |
| [`JS_PromiseResult`](./promises#JS_PromiseResult) | Returns the value or the reason of a settled promise. |
| [`JS_PromiseState`](./promises#JS_PromiseState) | Returns the state of a promise. |
| [`JS_PromiseThen`](./promises#JS_PromiseThen) | Adds reactions to a promise. |
| [`JS_QueryObjects`](./profiling#JS_QueryObjects) | Finds all objects that have an object among their prototypes, such as all instances of a class. |
| [`JS_ReadObject`](./eval#JS_ReadObject) | Reads bytes made by `JS_WriteObject()`. |
| [`JS_ReadObject2`](./eval#JS_ReadObject2) | Works like `JS_ReadObject()` and also lists the shared memory in the value. |
| [`JS_ReadObjectOwned`](./eval#JS_ReadObjectOwned) | Works like `JS_ReadObject()` without copying the bytes. |
| [`js_realloc`](./memory#js_realloc) | Resizes a block. |
| [`js_realloc_rt`](./memory#js_realloc_rt) | Resizes a block. |
| [`JS_ReleaseSpareMemory`](./embed/runtime#JS_ReleaseSpareMemory) | Gives free memory back to the system. |
| [`JS_RequestDebugInterrupt`](./debug-hooks#JS_RequestDebugInterrupt) | Asks the program to call the interrupt handler. |
| [`JS_RequestInterrupt`](./embed/runtime#JS_RequestInterrupt) | Runs a function on the thread of the runtime as soon as the program checks for it, also while it sleeps in `Atomics.wait()`. |
| [`JS_ResetUncatchableError`](./errors#JS_ResetUncatchableError) | Makes the pending error catchable again, without taking it. |
| [`JS_ResolveModule`](./modules#JS_ResolveModule) | Loads everything that a module imports. |
| [`JS_RestartFrame`](./debug-stack#JS_RestartFrame) | Leaves a frame and all it has called, and calls its function again with its current arguments. |
| [`JS_RestoreMemoryLimit`](./debug-hooks#JS_RestoreMemoryLimit) | Brings the old memory limit back after a pause. |
| [`JS_RevokeProxy`](./embed/values#JS_RevokeProxy) | Switches a proxy off, like the `revoke` function of `Proxy.revocable()`. |
| [`JS_RunGC`](./memory#JS_RunGC) | Runs a full collection of cycles now. |
| [`JS_RunGCPieces`](./memory#JS_RunGCPieces) | Lets the collector work while the program is idle, for example after a frame. |
| [`JS_RunJobs`](./embed/jobs#JS_RunJobs) | Runs jobs until the queue is empty, also those that are added meanwhile. |
| [`JS_RunPendingGC`](./memory#JS_RunPendingGC) | Runs the collection that was noted, if there is one. |
| [`JS_RunScript`](./embed/scripts#JS_RunScript) | Runs a compiled script in a context. |
| [`JS_SealObject`](./objects#JS_SealObject) | Seals an object, like `Object.seal()` |
| [`JS_SetAsyncWaitWake`](./promises#JS_SetAsyncWaitWake) | Sets a function that wakes the event loop when a promise can be settled. |
| [`JS_SetCanBlock`](./runtime#JS_SetCanBlock) | Sets whether `Atomics.wait()` may block the thread of this runtime. |
| [`JS_SetClassProto`](./classes#JS_SetClassProto) | Sets the prototype of new objects of a class in one context. |
| [`JS_SetCodegenHook`](./embed/scripts#JS_SetCodegenHook) | Sets a function that decides whether `eval()` and `Function()` may compile a text. |
| [`JS_SetCompileMode`](./eval#JS_SetCompileMode) | Sets how source is compiled when the call does not say so. |
| [`JS_SetConstructor`](./functions#JS_SetConstructor) | Links a constructor with its prototype object |
| [`JS_SetConstructorBit`](./functions#JS_SetConstructorBit) | Sets whether an object can be called with `new`. |
| [`JS_SetContextHostValue`](./embed/#JS_SetContextHostValue) | Changes the value in the slot of a context, and frees the one that was there. |
| [`JS_SetContextJobQueue`](./embed/jobs#JS_SetContextJobQueue) | Chooses the queue for the jobs of a context. |
| [`JS_SetContextOpaque`](./context#JS_SetContextOpaque) | Stores a pointer of the host in the context. |
| [`JS_SetContextPromiseHooks`](./embed/jobs#JS_SetContextPromiseHooks) | Sets JavaScript functions that are told what happens to promises of a context. |
| [`JS_SetContinuationData`](./embed/jobs#JS_SetContinuationData) | Sets the value that goes along with promises. |
| [`JS_SetDeathHook`](./embed/runtime#JS_SetDeathHook) | Sets the function that is told when the value of a cell dies. |
| [`JS_SetDebugCodegen`](./debug-inspect#JS_SetDebugCodegen) | Makes `eval()` and `Function()` work for a debugger even if the host refuses them with `JS_SetCodegenHook()`. |
| [`JS_SetDebugCoverage`](./profiling#JS_SetDebugCoverage) | Chooses what is counted. |
| [`JS_SetDebugErrorHandler`](./debug-hooks#JS_SetDebugErrorHandler) | Sets a function that is called when an `Error` gets its stack trace, while the frames are still there. |
| [`JS_SetDebugExceptionHandler`](./debug-hooks#JS_SetDebugExceptionHandler) | Sets a function that is called where a program throws, before the stack is unwound. |
| [`JS_SetDebugInterruptHandler`](./debug-hooks#JS_SetDebugInterruptHandler) | Sets a function that the running program calls soon after `JS_RequestDebugInterrupt()`. |
| [`JS_SetDebugMemoryHandler`](./debug-hooks#JS_SetDebugMemoryHandler) | Sets a function that is asked when the limit of `JS_SetMemoryLimit()` is reached. |
| [`JS_SetDebugPrivateNames`](./debug-inspect#JS_SetDebugPrivateNames) | Lets code that is compiled use private names from outside of their class, as in `object.#name`. |
| [`JS_SetDebugPromiseHook`](./promises#JS_SetDebugPromiseHook) | Sets a second hook, for a debugger. |
| [`JS_SetDebugQuietFilter`](./debug-inspect#JS_SetDebugQuietFilter) | Sets a function that says which other native functions may be called during such an evaluation. |
| [`JS_SetDebugReturnValue`](./debug-hooks#JS_SetDebugReturnValue) | Makes a function return something else. |
| [`JS_SetDebugRunEndHandler`](./debug-hooks#JS_SetDebugRunEndHandler) | Sets a function that is called when the host takes an exception with `JS_GetException()` and no JavaScript runs any more. |
| [`JS_SetDebugScopeVariable`](./debug-stack#JS_SetDebugScopeVariable) | Changes a variable in one scope. |
| [`JS_SetDebugScriptHandler`](./debug-scripts#JS_SetDebugScriptHandler) | Sets a function that hears of each script after it was compiled and before it runs, and of those that cannot be compiled. |
| [`JS_SetDebugSideEffects`](./debug-inspect#JS_SetDebugSideEffects) | Forbids code to change anything but objects that it made itself, or allows it again. |
| [`JS_SetDebugTraceArmed`](./debug-hooks#JS_SetDebugTraceArmed) | Turns the trace handler off and on again, which is cheap. |
| [`JS_SetDebugTraceHandler`](./debug-hooks#JS_SetDebugTraceHandler) | Sets a function that is called in front of statements, where it can stop the program. |
| [`JS_SetDebugWasm`](./debug-scripts#JS_SetDebugWasm) | Lets the program stop in WebAssembly too. |
| [`JS_SetDetachKey`](./embed/buffers#JS_SetDetachKey) | Protects a buffer, so that only who knows the key can detach it. |
| [`JS_SetDumpFlags`](./runtime#JS_SetDumpFlags) | Sets which debug output the runtime prints. |
| [`JS_SetDynamicImportFunc`](./modules#JS_SetDynamicImportFunc) | Sets a function that answers `import()` in the host's own time. |
| [`JS_SetGCBound`](./memory#JS_SetGCBound) | Limits the garbage in cycles that may wait. |
| [`JS_SetGCDeferred`](./memory#JS_SetGCDeferred) | Puts off automatic collections, so that the host can run them when the program is idle. |
| [`JS_SetGCHooks`](./embed/runtime#JS_SetGCHooks) | Sets functions that are told of collections and of memory running out. |
| [`JS_SetGCPacingCap`](./memory#JS_SetGCPacingCap) | Sets how far the engine may put off collections that find little garbage. |
| [`JS_SetGCPieces`](./memory#JS_SetGCPieces) | Splits collections into short pieces that run between parts of the program, instead of one long stop. |
| [`JS_SetGCThreshold`](./memory#JS_SetGCThreshold) | Sets how much memory may be in use before a collection starts by itself. |
| [`JS_SetHostEndsJobs`](./embed/runtime#JS_SetHostEndsJobs) | Lets the host say when a job ends. |
| [`JS_SetHostFieldPointer`](./embed/objects#JS_SetHostFieldPointer) | Puts a pointer in a field, clears its value bit and frees what was there. |
| [`JS_SetHostFieldValue`](./embed/objects#JS_SetHostFieldValue) | Puts a value in a field, sets its value bit and frees what was there. |
| [`JS_SetHostHooks`](./embed/objects#JS_SetHostHooks) | Sets the hooks of the runtime. |
| [`JS_SetHostPromiseRejectionTracker`](./promises#JS_SetHostPromiseRejectionTracker) | Sets a function that hears of rejections nobody handles. |
| [`JS_SetHostState`](./embed/#JS_SetHostState) | Gives the runtime your host state. |
| [`JS_SetImmutableArrayBuffer`](./buffers#JS_SetImmutableArrayBuffer) | Makes an `ArrayBuffer` immutable, or mutable again. |
| [`JS_SetImmutablePrototype`](./embed/values#JS_SetImmutablePrototype) | Fixes the prototype of an object. |
| [`JS_SetImportHooks`](./embed/scripts#JS_SetImportHooks) | Sets what `import()` and `import.meta` do. |
| [`JS_SetIndexSloppy`](./embed/objects#JS_SetIndexSloppy) | Writes an element the way code outside of strict mode does. |
| [`JS_SetInterruptHandler`](./runtime#JS_SetInterruptHandler) | Sets a function that is called now and then while JavaScript runs. |
| [`JS_SetIsHTMLDDA`](./objects#JS_SetIsHTMLDDA) | Makes an object behave like `document.all` in a browser |
| [`JS_SetJITMemoryLimit`](./jit#JS_SetJITMemoryLimit) | Limits the machine code of a runtime. |
| [`JS_SetJITMode`](./jit#JS_SetJITMode) | Sets how much the JIT does. |
| [`JS_SetJITProfile`](./jit#JS_SetJITProfile) | Gives a runtime the profile of an earlier run. |
| [`JS_SetJSONLazyEnabled`](./runtime#JS_SetJSONLazyEnabled) | Does nothing. |
| [`JS_SetLargeStore`](./runtime#JS_SetLargeStore) | Gives large strings a place outside of the memory, for when it runs short. |
| [`JS_SetLength`](./objects#JS_SetLength) | Assigns to the `length` property. |
| [`JS_SetMaxStackSize`](./runtime#JS_SetMaxStackSize) | Sets how much of the C stack JavaScript may use. |
| [`JS_SetMemoryHandler`](./runtime#JS_SetMemoryHandler) | Sets a function that is asked when memory runs out. |
| [`JS_SetMemoryLimit`](./runtime#JS_SetMemoryLimit) | Sets how much memory the runtime may allocate. |
| [`JS_SetMemoryTarget`](./runtime#JS_SetMemoryTarget) | Sets the memory use that the engine tries to stay under. |
| [`JS_SetModuleExport`](./modules#JS_SetModuleExport) | Sets the value of an export. |
| [`JS_SetModuleExportList`](./modules#JS_SetModuleExportList) | Sets the values of the exports of a property list. |
| [`JS_SetModuleLoaderFunc`](./modules#JS_SetModuleLoaderFunc) | Sets how `import` finds and loads modules. |
| [`JS_SetModuleLoaderFunc2`](./modules#JS_SetModuleLoaderFunc2) | Works like `JS_SetModuleLoaderFunc()` with support for import attributes, as in `with { type |
| [`JS_SetModuleNormalizeFunc2`](./modules#JS_SetModuleNormalizeFunc2) | Sets a function that turns a specifier into a full name and sees the import attributes. |
| [`JS_SetModulePrivateValue`](./modules#JS_SetModulePrivateValue) | Attaches a value to a module, which scripts cannot see. |
| [`JS_SetNextScriptColumn`](./debug-scripts#JS_SetNextScriptColumn) | Sets the column where the next text to be compiled starts. |
| [`JS_SetNextScriptId`](./debug-scripts#JS_SetNextScriptId) | Sets the number of the next script. |
| [`JS_SetNursery`](./memory#JS_SetNursery) | Turns the nursery on or off. |
| [`JS_SetOpaque`](./classes#JS_SetOpaque) | Connects an object with a C pointer. |
| [`JS_SetOwnerThread`](./embed/runtime#JS_SetOwnerThread) | Moves the runtime to the calling thread. |
| [`JS_SetPrepareStackHook`](./embed/jobs#JS_SetPrepareStackHook) | Sets a function that makes the value of `error.stack`. |
| [`JS_SetPromiseHook`](./promises#JS_SetPromiseHook) | Sets a function that hears of each step in the life of every promise. |
| [`JS_SetPromiseRejectHook`](./embed/jobs#JS_SetPromiseRejectHook) | Sets a function that hears of promises that are rejected without a handler, and of ones that are settled twice. |
| [`JS_SetProperty`](./objects#JS_SetProperty) | Assigns to the property named by an atom. |
| [`JS_SetPropertyFunctionList`](./functions#JS_SetPropertyFunctionList) | Defines many functions, accessors and constants on an object at once. |
| [`JS_SetPropertyInt64`](./objects#JS_SetPropertyInt64) | Assigns to an element by an index of 64 bits. |
| [`JS_SetPropertySloppy`](./embed/objects#JS_SetPropertySloppy) | Writes a property the way code outside of strict mode does, where a refusal is no error. |
| [`JS_SetPropertyStr`](./objects#JS_SetPropertyStr) | Assigns to the property named by a C string. |
| [`JS_SetPropertyUint32`](./objects#JS_SetPropertyUint32) | Assigns to an element by its index. |
| [`JS_SetPropertyValue`](./objects#JS_SetPropertyValue) | Assigns to the property named by a value. |
| [`JS_SetPrototype`](./objects#JS_SetPrototype) | Changes the prototype of an object, like `Object.setPrototypeOf()`. |
| [`JS_SetQuietFunction`](./debug-inspect#JS_SetQuietFunction) | Allows a function that a module of the host adds to the language to be called during such an evaluation. |
| [`JS_SetRandomSource`](./runtime#JS_SetRandomSource) | Sets where the engine takes random bytes from. |
| [`JS_SetRuntimeInfo`](./runtime#JS_SetRuntimeInfo) | Gives the runtime a name, which is shown in memory dumps. |
| [`JS_SetRuntimeOpaque`](./runtime#JS_SetRuntimeOpaque) | Stores a pointer of the host in the runtime. |
| [`JS_SetSharedArrayBufferFunctions`](./buffers#JS_SetSharedArrayBufferFunctions) | Sets how the memory of `SharedArrayBuffer` objects is allocated and counted. |
| [`JS_SetStackTraceLimit`](./embed/jobs#JS_SetStackTraceLimit) | Sets how many frames errors of a context keep. |
| [`JS_SetSyntheticExport`](./embed/scripts#JS_SetSyntheticExport) | Sets an export of a module from `JS_NewSyntheticModule()`. |
| [`JS_SettleAsyncWaits`](./promises#JS_SettleAsyncWaits) | Settles the promises that were notified or whose time is over. |
| [`JS_SettlePromise`](./embed/jobs#JS_SettlePromise) | Resolves or rejects a promise. |
| [`JS_SetUncatchableError`](./errors#JS_SetUncatchableError) | Marks an error as uncatchable. |
| [`JS_SetVariableAtLevel`](./debug-stack#JS_SetVariableAtLevel) | Changes a variable of a frame. |
| [`JS_SetWasmCache`](./wasm#JS_SetWasmCache) | Keeps the machine code of modules in a place of your own. |
| [`JS_SetWasmCacheDir`](./wasm#JS_SetWasmCacheDir) | Keeps the machine code of modules in a folder, so that the next run of the program does not have to compile them. |
| [`JS_SetWasmCodegenHook`](./embed/buffers#JS_SetWasmCodegenHook) | Sets a function that decides whether WebAssembly may be compiled. |
| [`JS_StartAllocationProfile`](./profiling#JS_StartAllocationProfile) | Starts recording where the program allocates memory. |
| [`JS_StartCPUProfile`](./profiling#JS_StartCPUProfile) | Starts recording where the program spends its time. |
| [`JS_StartJITTraining`](./jit#JS_StartJITTraining) | Makes a runtime learn everything that code compiled ahead of time needs. |
| [`js_std_add_helpers`](./libc#js_std_add_helpers) | Adds `console.log()` and `print()` to the global object, and the arguments of the program as `scriptArgs`. |
| [`js_std_await`](./libc#js_std_await) | Runs the event loop until a promise is settled. |
| [`js_std_cmd`](./libc#js_std_cmd) | Connects `quickjs-libc.c` with the engine. |
| [`js_std_dump_error`](./libc#js_std_dump_error) | Takes the pending exception and prints it to the standard error output, with its stack trace. |
| [`js_std_eval_binary`](./libc#js_std_eval_binary) | Runs bytecode made by `qjsc`. |
| [`js_std_free_handlers`](./libc#js_std_free_handlers) | Frees the timers and handlers of a runtime. |
| [`js_std_init_handlers`](./libc#js_std_init_handlers) | Prepares a runtime for the modules and the event loop. |
| [`js_std_loop`](./libc#js_std_loop) | Runs jobs, timers and input handlers until nothing is left to wait for. |
| [`js_std_loop_once`](./libc#js_std_loop_once) | Runs all jobs that are ready and at most one timer, and returns without waiting. |
| [`js_std_poll_io`](./libc#js_std_poll_io) | Waits for files that can be read or written and runs the handlers that `os.setReadHandler()` and `os.setWriteHandler()` set for them. |
| [`js_std_promise_rejection_tracker`](./libc#js_std_promise_rejection_tracker) | Reports rejected promises that nobody handles. |
| [`js_std_set_worker_new_context_func`](./libc#js_std_set_worker_new_context_func) | Sets how a worker makes its context. |
| [`js_std_set_worker_new_runtime_func`](./libc#js_std_set_worker_new_runtime_func) | Sets how a worker makes its runtime. |
| [`JS_StopAllocationProfile`](./profiling#JS_StopAllocationProfile) | Ends the recording and drops what was recorded. |
| [`JS_StopCPUProfile`](./profiling#JS_StopCPUProfile) | Ends a profile and returns it. |
| [`JS_StoreData`](./embed/buffers#JS_StoreData) | Returns the memory of a store. |
| [`JS_StoreIsResizable`](./embed/buffers#JS_StoreIsResizable) | Checks whether the length of a store can change. |
| [`JS_StoreIsShared`](./embed/buffers#JS_StoreIsShared) | Checks whether a store is for a `SharedArrayBuffer`. |
| [`JS_StoreLength`](./embed/buffers#JS_StoreLength) | Returns the length of a store. |
| [`JS_StoreMaxLength`](./embed/buffers#JS_StoreMaxLength) | Returns how long a store can get. |
| [`JS_StoreUnref`](./embed/buffers#JS_StoreUnref) | Gives a count of a store back. |
| [`js_strdup`](./memory#js_strdup) | Copies a C string. |
| [`js_string_codePointRange`](./strings#js_string_codePointRange) | Makes a string of all code points from `argv[0]` up to, but not including, `argv[1]`. |
| [`JS_StringIsWide`](./embed/values#JS_StringIsWide) | Checks how a string is stored. |
| [`JS_StringLength`](./embed/values#JS_StringLength) | Returns the length of a string. |
| [`js_strndup`](./memory#js_strndup) | Copies the first `n` bytes of a string and adds a terminating zero. |
| [`JS_SymbolFor`](./embed/values#JS_SymbolFor) | Returns the symbol that `Symbol.for()` gives for a key. |
| [`JS_TerminateExecution`](./embed/runtime#JS_TerminateExecution) | Asks the program to end. |
| [`JS_Throw`](./errors#JS_Throw) | Throws a value. |
| [`JS_ThrowDOMException`](./errors#JS_ThrowDOMException) | Throws a `DOMException`. |
| [`JS_ThrowInternalError`](./errors#JS_ThrowInternalError) | Throws an `InternalError`, which a script cannot catch. |
| [`JS_ThrowOutOfMemory`](./errors#JS_ThrowOutOfMemory) | Throws the error for missing memory. |
| [`JS_ThrowPlainError`](./errors#JS_ThrowPlainError) | Throws an `Error`. |
| [`JS_ThrowRangeError`](./errors#JS_ThrowRangeError) | Throws a `RangeError`. |
| [`JS_ThrowReferenceError`](./errors#JS_ThrowReferenceError) | Throws a `ReferenceError`. |
| [`JS_ThrowSideEffect`](./debug-inspect#JS_ThrowSideEffect) | Throws the error that a debugger shows when code tried to change something. |
| [`JS_ThrowSyntaxError`](./errors#JS_ThrowSyntaxError) | Throws a `SyntaxError`. |
| [`JS_ThrowTypeError`](./errors#JS_ThrowTypeError) | Throws a `TypeError`. |
| [`JS_ToBigInt64`](./values#JS_ToBigInt64) | Converts a value to a BigInt and returns its low 64 bits. |
| [`JS_ToBigUint64`](./values#JS_ToBigUint64) | Converts a value to a BigInt and returns its low 64 bits as an unsigned integer. |
| [`JS_ToBool`](./values#JS_ToBool) | Converts a value to a boolean in C. |
| [`JS_ToBoolean`](./values#JS_ToBoolean) | Converts a value to a JavaScript boolean, like `Boolean(val)`. |
| [`JS_ToCString`](./strings#JS_ToCString) | Converts a value to a UTF-8 string that C can read. |
| [`JS_ToCStringLen`](./strings#JS_ToCStringLen) | Converts a value to a UTF-8 string and returns its length too. |
| [`JS_ToCStringLen2`](./strings#JS_ToCStringLen2) | Works like `JS_ToCStringLen()` and can write CESU-8. |
| [`JS_ToCStringLenUTF16`](./strings#JS_ToCStringLenUTF16) | Converts a value to UTF-16 in the byte order of the machine and returns its length too. |
| [`JS_ToCStringUTF16`](./strings#JS_ToCStringUTF16) | Converts a value to UTF-16 in the byte order of the machine. |
| [`JS_ToFloat64`](./values#JS_ToFloat64) | Converts a value to a double. |
| [`JS_ToIndex`](./values#JS_ToIndex) | Converts a value to an index from `0` to 2^53 - 1. |
| [`JS_ToInt32`](./values#JS_ToInt32) | Converts a value to a 32-bit integer. |
| [`JS_ToInt64`](./values#JS_ToInt64) | Converts a value to a 64-bit integer. |
| [`JS_ToInt64Ext`](./values#JS_ToInt64Ext) | Converts a number or a BigInt to a 64-bit integer. |
| [`JS_ToNumber`](./values#JS_ToNumber) | Converts a value to a number, like unary `+`. |
| [`JS_ToObject`](./objects#JS_ToObject) | Converts a value to an object |
| [`JS_ToObjectString`](./objects#JS_ToObjectString) | Returns what `Object.prototype.toString.call(val)` returns, for example `"[object Array]"`. |
| [`JS_ToPropertyKey`](./strings#JS_ToPropertyKey) | Converts a value to a property key |
| [`JS_ToString`](./strings#JS_ToString) | Converts a value to a string, like `String(val)`, but throws for a symbol. |
| [`JS_ToUint32`](./values#JS_ToUint32) | Converts a value to an unsigned 32-bit integer. |
| [`JS_UpdateStackTop`](./runtime#JS_UpdateStackTop) | Records the current position of the C stack, which the stack overflow check measures from. |
| [`JS_VALUE_GET_BOOL`](./values#JS_VALUE_GET_BOOL) | Reads the boolean of a value whose tag is `JS_TAG_BOOL`. |
| [`JS_VALUE_GET_FLOAT64`](./values#JS_VALUE_GET_FLOAT64) | Reads the double of a value whose tag is `JS_TAG_FLOAT64`. |
| [`JS_VALUE_GET_INT`](./values#JS_VALUE_GET_INT) | Reads the integer of a value whose tag is `JS_TAG_INT`. |
| [`JS_VALUE_GET_NORM_TAG`](./values#JS_VALUE_GET_NORM_TAG) | Returns the tag of a value, and always `JS_TAG_FLOAT64` for a double. |
| [`JS_VALUE_GET_PTR`](./values#JS_VALUE_GET_PTR) | Returns the address of a value on the heap. |
| [`JS_VALUE_GET_SHORT_BIG_INT`](./values#JS_VALUE_GET_SHORT_BIG_INT) | Reads a BigInt that is stored in the value itself, whose tag is `JS_TAG_SHORT_BIG_INT`. |
| [`JS_VALUE_GET_TAG`](./values#JS_VALUE_GET_TAG) | Returns the tag of a value. |
| [`JS_VALUE_HAS_REF_COUNT`](./values#JS_VALUE_HAS_REF_COUNT) | Checks whether a value is on the heap and counted. |
| [`JS_VALUE_IS_NAN`](./values#JS_VALUE_IS_NAN) | Checks whether a value is `NaN`. |
| [`JS_ValueToAtom`](./strings#JS_ValueToAtom) | Converts a value to a property key and returns its atom. |
| [`JS_WasmModuleBytes`](./embed/buffers#JS_WasmModuleBytes) | Returns the bytes that a module was compiled from. |
| [`JS_WasmModuleRef`](./embed/buffers#JS_WasmModuleRef) | Takes a count of a module. |
| [`JS_WasmModuleUnref`](./embed/buffers#JS_WasmModuleUnref) | Gives a count of a module back. |
| [`JS_WeakCellClear`](./embed/runtime#JS_WeakCellClear) | Ends a cell. |
| [`JS_WeakCellInit`](./embed/runtime#JS_WeakCellInit) | Makes a cell refer to an object or symbol. |
| [`JS_WriteCode`](./embed/scripts#JS_WriteCode) | Turns compiled code into bytes that you can store. |
| [`JS_WriteHeapSnapshot`](./profiling#JS_WriteHeapSnapshot) | Writes everything that the runtime keeps alive, and what keeps it alive. |
| [`JS_WriteJITCode`](./jit#JS_WriteJITCode) | Writes the compiled code to a file. |
| [`JS_WriteJITLessons`](./jit#JS_WriteJITLessons) | Writes what was noted since `JS_LoadJITCode()`. |
| [`JS_WriteJITProfile`](./jit#JS_WriteJITProfile) | Writes what this run has learned about its hot functions. |
| [`JS_WriteObject`](./eval#JS_WriteObject) | Turns a value or compiled code into bytes. |
| [`JS_WriteObject2`](./eval#JS_WriteObject2) | Works like `JS_WriteObject()` and also lists the shared memory in the value. |
| [`qjs_aot_fact_absent`](./jit#qjs_aot_fact_absent) | Makes a pending group expect that the object has no own property of this name. |
| [`qjs_aot_fact_break`](./jit#qjs_aot_fact_break) | Breaks a group and clears the bits that depend on it. |
| [`qjs_aot_fact_depend`](./jit#qjs_aot_fact_depend) | Ties bits of a 32-bit word to a group. |
| [`qjs_aot_fact_depend64`](./jit#qjs_aot_fact_depend64) | Ties bits of a facts word to a group. |
| [`qjs_aot_fact_expect`](./jit#qjs_aot_fact_expect) | Sets the value that a pending group expects of an own data property. |
| [`qjs_aot_fact_expect_proto`](./jit#qjs_aot_fact_expect_proto) | Sets the prototype that a pending group expects. |
| [`qjs_aot_fact_getter`](./jit#qjs_aot_fact_getter) | Makes a group that watches a getter |
| [`qjs_aot_fact_method`](./jit#qjs_aot_fact_method) | Makes a group that watches a method |
| [`qjs_aot_fact_new`](./jit#qjs_aot_fact_new) | Makes a group that watches an object. |
| [`qjs_aot_fact_proto_is`](./jit#qjs_aot_fact_proto_is) | Makes a group that watches the prototype of an object. |
| [`qjs_aot_fact_state`](./jit#qjs_aot_fact_state) | Returns the state of a group. |
| [`qjs_aot_fact_validate`](./jit#qjs_aot_fact_validate) | Compares the object with what a pending group expects, and makes the group valid when it matches. |
| [`qjs_aot_facts_breaks`](./jit#qjs_aot_facts_breaks) | Counts the groups of a runtime that were broken. |
| [`qjs_aot_facts_commit`](./jit#qjs_aot_facts_commit) | Sets bits of a facts word if everything they depend on holds. |
| [`QJS_AOT_FACTS_OK`](./jit#QJS_AOT_FACTS_OK) | Checks whether bits of a facts word are all set. |
| [`qjs_aot_facts_undepend`](./jit#qjs_aot_facts_undepend) | Forgets everything that the bits of a facts word depend on. |
| [`qjs_aot_layout_depend`](./jit#qjs_aot_layout_depend) | Ties bits of a facts word to a layout, which is broken when an object that has it is changed in a way it does not allow. |
| [`qjs_aot_layouts_broken`](./jit#qjs_aot_layouts_broken) | Returns which layouts are broken. |
| [`qjs_aot_runtime_bound`](./jit#qjs_aot_runtime_bound) | Counts the functions of a runtime that run code of a compiled unit. |
| [`qjs_aot_runtime_bundle`](./jit#qjs_aot_runtime_bundle) | Returns which program the unit was made for. |
| [`qjs_atom_of`](./embed/values#qjs_atom_of) | Returns the atom that a string or symbol is. |
| [`qjs_class_id`](./embed/objects#qjs_class_id) | Returns the class id of an object. |
| [`qjs_dup`](./embed/#qjs_dup) | Takes a count of a value. |
| [`qjs_host_template`](./embed/objects#qjs_host_template) | Returns the template of an object with internal fields. |
| [`qjs_is_counted`](./embed/#qjs_is_counted) | Checks whether a value has counted memory behind it. |
| [`qjs_is_host_object`](./embed/objects#qjs_is_host_object) | Checks whether a value is an object with internal fields. |
| [`qjs_is_object`](./embed/objects#qjs_is_object) | Checks whether a value is an object. |
| [`qjs_uncount`](./embed/#qjs_uncount) | Gives a count back without freeing at once. |

## Types

| Name | Summary |
|---|---|
| [`JS_MarkFunc`](./memory#JS_MarkFunc) | The collector's own function, handed to `gc_mark`. |
| [`JSAotFact`](./jit#JSAotFact) | A group of facts about one object. |
| [`JSAsyncWaitWakeFunc`](./promises#JSAsyncWaitWakeFunc) | Wakes the event loop of a runtime. |
| [`JSAtom`](./strings#JSAtom) | A number that stands for a property name. |
| [`JSCClosure`](./functions#JSCClosure) | Like `JSCFunction`, with a C pointer that the function keeps. |
| [`JSCClosureFinalizerFunc`](./functions#JSCClosureFinalizerFunc) | Frees the pointer of a function made with `JS_NewCClosure()`, when the function is gone. |
| [`JSCFunction`](./functions#JSCFunction) | A C function that JavaScript can call. |
| [`JSCFunctionData`](./functions#JSCFunctionData) | Like `JSCFunction`, with JavaScript values that the function keeps. |
| [`JSCFunctionEnum`](./functions#JSCFunctionEnum) | The kinds of C functions. |
| [`JSCFunctionListEntry`](./functions#JSCFunctionListEntry) | One entry of a property list. |
| [`JSCFunctionMagic`](./functions#JSCFunctionMagic) | Like `JSCFunction`, with a number that tells which JavaScript function was called. |
| [`JSCFunctionType`](./functions#JSCFunctionType) | A C function of any kind. |
| [`JSClassCall`](./classes#JSClassCall) | Runs when an object of the class is called. |
| [`JSClassDef`](./classes#JSClassDef) | Describes a class. |
| [`JSClassExoticMethods`](./classes#JSClassExoticMethods) | Takes over access to the properties of the objects of a class. |
| [`JSClassFinalizer`](./classes#JSClassFinalizer) | Frees what an object holds, when the object is freed. |
| [`JSClassGCMark`](./classes#JSClassGCMark) | Tells the collector which values an object holds. |
| [`JSClassID`](./classes#JSClassID) | The number of a class in a runtime. |
| [`JSContext`](./context#JSContext) | A context. |
| [`JSDebugCoverage`](./profiling#JSDebugCoverage) | The counts of a function. |
| [`JSDebugErrorFunc`](./debug-hooks#JSDebugErrorFunc) | Called when an `Error` gets its stack trace. |
| [`JSDebugExceptionFunc`](./debug-hooks#JSDebugExceptionFunc) | Called for an exception. |
| [`JSDebugFrameInfo`](./debug-stack#JSDebugFrameInfo) | Describes a frame. |
| [`JSDebugInterruptFunc`](./debug-hooks#JSDebugInterruptFunc) | Called on the thread of the runtime after a request. |
| [`JSDebugKind`](./debug-inspect#JSDebugKind) | Kinds of objects. |
| [`JSDebugLocalVar`](./debug-stack#JSDebugLocalVar) | A variable from `JS_GetLocalVariablesAtLevel()`. |
| [`JSDebugMemoryFunc`](./debug-hooks#JSDebugMemoryFunc) | Decides whether the program gets more memory, so that it can be stopped and looked at. |
| [`JSDebugQuietFunc`](./debug-inspect#JSDebugQuietFunc) | Decides whether a native function may be called. |
| [`JSDebugRunEndFunc`](./debug-hooks#JSDebugRunEndFunc) | Called when everything that led to an exception is over. |
| [`JSDebugScope`](./debug-stack#JSDebugScope) | A scope from `JS_GetDebugScopes()`. |
| [`JSDebugScript`](./debug-scripts#JSDebugScript) | Describes a script. |
| [`JSDebugScriptFunc`](./debug-scripts#JSDebugScriptFunc) | Called for a script. |
| [`JSDebugStop`](./debug-scripts#JSDebugStop) | A place where the program can stop. |
| [`JSDebugTraceFunc`](./debug-hooks#JSDebugTraceFunc) | Called where the program can stop. |
| [`JSDynamicImportFunc`](./modules#JSDynamicImportFunc) | Called for each `import()`. |
| [`JSEvalOptions`](./eval#JSEvalOptions) | Options for `JS_Eval2()` and `JS_EvalThis2()`. |
| [`JSFieldType`](./functions#JSFieldType) | What a field read by `JS_NewFieldGetter()` holds. |
| [`JSFreeBytecodeFunc`](./eval#JSFreeBytecodeFunc) | Frees a buffer that the engine was given to keep. |
| [`JSFreeStringDataFunc`](./strings#JS_NewStringExternal) | Gives the text of a `JS_NewStringExternal()` string back. |
| [`JSHeapSnapshotOptions`](./profiling#JSHeapSnapshotOptions) | Options for `JS_WriteHeapSnapshot()`. |
| [`JSHeapSnapshotSink`](./profiling#JSHeapSnapshotSink) | The snapshot that is being written. |
| [`JSHostPromiseRejectionTracker`](./promises#JSHostPromiseRejectionTracker) | Called when a promise without a handler is rejected, and again when it gets a handler later. |
| [`JSInspectWriteFunc`](./profiling#JSInspectWriteFunc) | Takes a piece of the snapshot. |
| [`JSInterruptHandler`](./runtime#JSInterruptHandler) | Decides whether the running script goes on. |
| [`JSJITUnit`](./jit#JSJITUnit) | Code compiled ahead of time that is linked into the program. |
| [`JSJobFunc`](./promises#JSJobFunc) | A job. |
| [`JSLoadFileFunc`](./libc#JSLoadFileFunc) | Reads a file for `js_module_load()`. |
| [`JSMallocFunctions`](./runtime#JSMallocFunctions) | The allocator given to `JS_NewRuntime2()`. |
| [`JSMemoryUsage`](./memory#JSMemoryUsage) | Filled by `JS_ComputeMemoryUsage()`. |
| [`JSModuleCheckSupportedImportAttributes`](./modules#JSModuleCheckSupportedImportAttributes) | Checks the attributes of an import before anything is loaded. |
| [`JSModuleDef`](./modules#JSModuleDef) | A module. |
| [`JSModuleInitFunc`](./modules#JSModuleInitFunc) | Sets the values of the exports of a C module with `JS_SetModuleExport()` or `JS_SetModuleExportList()`. |
| [`JSModuleLoaderFunc`](./modules#JSModuleLoaderFunc) | Loads a module. |
| [`JSModuleLoaderFunc2`](./modules#JSModuleLoaderFunc2) | Like `JSModuleLoaderFunc`, with the import attributes. |
| [`JSModuleNormalizeFunc`](./modules#JSModuleNormalizeFunc) | Turns a module specifier into a full name. |
| [`JSModuleNormalizeFunc2`](./modules#JSModuleNormalizeFunc2) | Like `JSModuleNormalizeFunc`, with the import attributes. |
| [`JSPromiseHook`](./promises#JSPromiseHook) | Called for a step in the life of a promise. |
| [`JSPromiseHookType`](./promises#JSPromiseHookType) | The steps that a `JSPromiseHook` hears of. |
| [`JSPromiseStateEnum`](./promises#JSPromiseStateEnum) | The states of a promise. |
| [`JSPropertyDescriptor`](./objects#JSPropertyDescriptor) | Describes a property. |
| [`JSPropertyEnum`](./objects#JSPropertyEnum) | One name from `JS_GetOwnPropertyNames()`. |
| [`JSQuietKind`](./debug-inspect#JSQuietKind) | What a function given to `JS_SetQuietFunction()` does. |
| [`JSReallocArrayBufferDataFunc`](./buffers#JSReallocArrayBufferDataFunc) | Manages the memory of a buffer made with `JS_NewArrayBuffer()` or `JS_NewUint8Array()`. |
| [`JSRuntime`](./runtime#JSRuntime) | A runtime. |
| [`JSRuntimeFinalizer`](./runtime#JSRuntimeFinalizer) | Frees resources that belong to a runtime. |
| [`JSSABTab`](./eval#JSSABTab) | Lists the memory of the `SharedArrayBuffer` objects in serialized data. |
| [`JSSharedArrayBufferFunctions`](./buffers#JSSharedArrayBufferFunctions) | The functions given to `JS_SetSharedArrayBufferFunctions()`. |
| [`JSTypedArrayEnum`](./buffers#JSTypedArrayEnum) | The types of typed arrays. |
| [`JSValue`](./values#JSValue) | Any JavaScript value. |
| [`JSValueConst`](./values#JSValueConst) | The same type, for a value that is only borrowed. |
| [`JSWasmCache`](./wasm#JSWasmCache) | Loads and stores machine code for `JS_SetWasmCache()`. |
| [`QJSBufferInfo`](./embed/buffers#QJSBufferInfo) | Describes a buffer. |
| [`QJSCode`](./embed/scripts#QJSCode) | Stored code to give to a compile function. |
| [`QJSCodegenHook`](./embed/scripts#QJSCodegenHook) | Decides whether a text may be compiled. |
| [`QJSDataSetter`](./embed/values#QJSDataSetter) | Takes the new value of a property from `JS_DefineNativeDataProperty()`. |
| [`QJSDeathHook`](./embed/runtime#QJSDeathHook) | Called once for each cell whose value died. |
| [`QJSFastFn`](./embed/functions#QJSFastFn) | A second way into a function, with C types. |
| [`QJSFastOptions`](./embed/functions#QJSFastOptions) | What a fast entry gets as its last argument when it asks for `QJS_FAST_OPTIONS`. |
| [`QJSFastType`](./embed/functions#QJSFastType) | The C types of a fast entry. |
| [`QJSFrame`](./embed/jobs#QJSFrame) | A stack frame. |
| [`QJSGCHooks`](./embed/runtime#QJSGCHooks) | Functions for `JS_SetGCHooks()`. |
| [`QJSHostCall`](./embed/functions#QJSHostCall) | What a `QJSHostCallback` gets. |
| [`QJSHostCallback`](./embed/functions#QJSHostCallback) | The C function behind a host function. |
| [`QJSHostFn`](./embed/functions#QJSHostFn) | Describes a host function. |
| [`QJSHostHooks`](./embed/objects#QJSHostHooks) | Called for all host objects but functions. |
| [`QJSHostState`](./embed/#QJSHostState) | A piece of memory of the host that it shares with the engine. |
| [`QJSHostTemplate`](./embed/objects#QJSHostTemplate) | Describes objects of one kind. |
| [`QJSImportHook`](./embed/scripts#QJSImportHook) | Loads a module for `import()`. |
| [`QJSImportMetaHook`](./embed/scripts#QJSImportMetaHook) | Fills `import.meta` of a module. |
| [`QJSInterceptors`](./embed/objects#QJSInterceptors) | Hooks that are asked before the properties of the object itself. |
| [`QJSJobErrorHook`](./embed/jobs#QJSJobErrorHook) | Takes an exception that a job threw. |
| [`QJSJobQueue`](./embed/jobs#QJSJobQueue) | A queue of jobs, such as the reactions of promises. |
| [`QJSKind`](./embed/values#QJSKind) | Kinds of values. |
| [`QJSLazyFunc`](./embed/values#QJSLazyFunc) | Returns the value of a property, for `JS_DefineLazyProperty()` and `JS_DefineNativeDataProperty()`. |
| [`QJSModuleRequest`](./embed/scripts#QJSModuleRequest) | A request for another module. |
| [`QJSModuleStatus`](./embed/scripts#QJSModuleStatus) | The steps of a module. |
| [`QJSPlace`](./embed/jobs#QJSPlace) | Where something was thrown. |
| [`QJSPrepareStackHook`](./embed/jobs#QJSPrepareStackHook) | Makes the value of `error.stack`. |
| [`QJSPromiseEvent`](./embed/jobs#QJSPromiseEvent) | What a `QJSRejectHook` is told of. |
| [`QJSRejectHook`](./embed/jobs#QJSRejectHook) | Called for a `QJSPromiseEvent`. |
| [`QJSResolveHook`](./embed/scripts#QJSResolveHook) | Finds the module for a request. |
| [`QJSScriptInfo`](./embed/scripts#QJSScriptInfo) | What is known about a script. |
| [`QJSSource`](./embed/scripts#QJSSource) | The text to compile and what is known about it. |
| [`QJSStalled`](./embed/scripts#QJSStalled) | A module that still waits. |
| [`QJSStore`](./embed/buffers#QJSStore) | The memory of a buffer. |
| [`QJSSyntheticSteps`](./embed/scripts#QJSSyntheticSteps) | Evaluates a module from `JS_NewSyntheticModule()`. |
| [`QJSViewInfo`](./embed/buffers#QJSViewInfo) | Describes a view. |
| [`QJSWasmModule`](./embed/buffers#QJSWasmModule) | A compiled WebAssembly module. |
| [`QJSWeakCell`](./embed/runtime#QJSWeakCell) | A weak reference to an object or symbol, in the memory of the host. |
