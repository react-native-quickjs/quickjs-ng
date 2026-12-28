/*
 * Copyright (c) Ammar Ahmed.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 *
 * The Chrome DevTools Protocol, for QuickJS. See quickjs-cdp.h.
 *
 * Protocol messages are JSON. They are read into and written from a small tree
 * of C structs, so that handling one neither allocates in nor throws into the
 * heap the debugger exists to observe. Only values of the program itself are
 * made with the engine.
 *
 * The parts are one translation unit: cdp-json.inc, cdp-values.inc,
 * cdp-runtime.inc, cdp-debugger.inc and cdp-profiler.inc.
 */

#include "quickjs-cdp.h"

#include "cutils.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/time.h>
#endif

#ifndef QJS_EMBED
#define QJS_EMBED 0
#endif
#if QJS_EMBED
#include "quickjs-embed.h"
#endif

typedef struct Json Json;
typedef struct QJSCDPSession Session;

/* The scripts that only the embedder tells of have ids from here on. */
#define FIRST_TOLD_SCRIPT 0x40000000

/* Something the engine compiled. Lines and columns from 0. */
typedef struct {
  uint32_t id;
  int context, group;
  char *url;  /* what the frontend calls it */
  char *name; /* what the embedder called it */
  char *source;
  size_t len;
  uint8_t *wasm; /* the bytes of a WebAssembly module, whose `source` is empty */
  size_t wasm_len;
  bool wasm_stops; /* the program can stop in one that was made of them */
  char *map_url, *build_id;
  char hash[65];
  int line, col, end_line, end_col, units;
  bool module, failed, named, bytecode;
  bool internal;     /* the agent's own: nobody is told */
  bool fresh;        /* it has not run yet */
  bool temporary;    /* a text given to eval(), forgotten when there are many */
  bool collected;    /* none of its functions is left */
  bool alive;        /* for forget_scripts() */
  bool instrumented; /* the program stops before it runs */
  bool have_stops;
  bool older;        /* than the debugger: its functions have no stops before need_stops() */
  bool told;         /* its text is from the embedder */
  JSDebugStop *stops;
  int nstops;
} Script;

typedef struct {
  char *id;
  int type;
  char *selector;
  char *condition;
  int line, col; /* from 0, as asked for */
  char *hint;    /* the text at the place it got */
  int prefix;    /* how far the text is from the place asked for, or -1 */
  uint32_t prefix_hash;
} Breakpoint;

/* Where a breakpoint is in a script. Lines and columns from 1. */
typedef struct {
  Session *session;
  char *bp;
  int type;
  uint32_t script;
  int line, col;
  char *condition;
  bool hit;
} Place;

typedef struct {
  int id;
  int context;
  JSContext *ctx; /* counted: what is asked of the object later runs there */
  JSValue value;
  char *group;
} Object;

/* A context the agent speaks for. The embedder owns it. */
typedef struct Context {
  JSContext *ctx;
  struct Context *next_gone;
  int id, group;
  char *name, *origin, *unique, *aux;
  struct Shown {
    int session;
    JSValue value;
  } *last; /* what the console of each session showed last */
  int nlast;
  Json *counters; /* of console.count() and console.time() */
} Context;

typedef struct {
  int id;
  JSValue func;
  JSContext *ctx;
} Compiled;

/* Where something was started that goes on later: a then(), an await, or a task
   of the embedder's. The next one up is named by its id and may be gone. */
typedef struct {
  uint32_t id, parent;
  const char *what; /* a constant, or `own` */
  char *own;
  Json *frames;
  char *outer_debugger; /* or a stack of another program is what led to it: whose, */
  uint32_t outer;       /* and its number there */
} AsyncStack;
enum { MAX_ASYNC_STACKS = 8192 };

typedef struct {
  const void *task;
  uint32_t stack;
  bool recurring;
} AsyncTask;

/* A task that another program's debugger knows the origin of. */
typedef struct {
  uint32_t id;
  char debugger[48];
  int running;
} ExternalStack;

/* A request that waits for a promise. Held by the two functions the promise
   was given, and in the agent's list while that is there. */
typedef struct Waiting {
  struct Waiting *next;
  QJSCDPAgent *agent; /* NULL: answered, or nobody is left to answer */
  Session *session;
  JSContext *ctx; /* not counted: the functions keep it */
  JSValue promise; /* kept until it is settled or its group is released */
  void *asker;
  int id;
  int mode, max_depth;
  bool repl, silent;
  char *group;
  bool lost; /* the promise is gone and never settled */
  bool gone; /* its context is, and the answer waits for the message at work */
} Waiting;

typedef enum { MESSAGE_CONSOLE, MESSAGE_EXCEPTION, MESSAGE_REVOKED } MessageKind;

typedef struct {
  MessageKind kind;
  const char *type;
  int refs, group, context;
  JSContext *ctx;
  double time;
  JSValue *args;
  int nargs;
  Json *trace, *text, *url, *details, *console;
  uint32_t behind; /* the stack that led to the one in `trace` */
  int line, col, script_id, exception_id;
} Message;

/* Where the last exception was thrown. */
typedef struct {
  JSValue value;
  Json *trace;
  int script_id, line, col;
} Throw;

/* Where an Error was made. `error` is only compared. A line without a stack is
   that of a mistake in a source. */
typedef struct {
  const void *error;
  Json *trace;
  int line, col;
} Made;

#define MAX_MADE 128 /* errors whose stacks are kept */

typedef struct {
  Json *id, *title;
  uint32_t recording;
} Profile;

/* An entry of a collection whose text is being made, and the one it is in. */
typedef struct Described {
  struct Described *up;
  const void *object;
} Described;

/* The text of a WebAssembly module that a frontend reads in parts. */
typedef struct {
  uint32_t id, script;
  int64_t next; /* the function the next part starts with, or -1 */
} WasmText;

typedef enum { STEP_NONE, STEP_OVER, STEP_INTO, STEP_OUT } StepKind;

/* On which exceptions the program stops. */
enum { EXC_CAUGHT = 1, EXC_UNCAUGHT = 2 };

/* What one frontend wants and holds. The session of the older interface is
   shared by all its frontends, of which each request names its own. */
struct QJSCDPSession {
  QJSCDPAgent *agent;
  Session *next;
  int number, group;
  void *handle;
  bool shared, trusted, dead;
  void *asker;     /* shared: who asked what is being answered */
  bool only_asker; /* shared: events go to who asked, too */

  bool runtime_enabled, console_enabled, custom_formatters;
  bool holds; /* the program waits for it, see qjs_cdp_wait_for() */
  int stack_size;
  Object *objs;
  int nobjs, next_obj;
  int *reported;
  int nreported;
  Json *bindings, *active, *placed;
  Compiled *compiled;
  int ncompiled;
  JSValue inspected[5];
  JSContext *inspected_ctx[5];
  int ninspected;

  bool debugger_enabled, stopping, breakpoints_active;
  bool skip_pauses, skip_by_host;
  bool stays; /* has not let the pause before a script go yet */
  int instrumentation, async_depth;
  WasmText *texts; /* of WebAssembly modules, that the frontend has not read to the end */
  int ntexts;
  uint32_t next_text;
  double cache_size; /* how much text it keeps of scripts that are gone, in bytes */
  Breakpoint **bps;
  int nbps;
  Json *reasons; /* why it asked for a pause */
  Json *skip_ranges, *enter_ranges;
  char *box_pattern;
  bool box_anonymous;
  Json *box_cache, *box_contexts, *box_ranges;

  bool profiler_enabled, coverage, coverage_counts, coverage_blocks;
  int sampling_interval;
  uint32_t own_recording;
  Profile *profiles;
  int nprofiles;
  bool heap_enabled, tracking, allocations;
  double tracked_at;
};

struct QJSCDPAgent {
  JSRuntime *rt;
  QJSCDPClient client;
  QJSCDPSendFunc *old_send;
  void *old_opaque;
  QJSCDPAgent *next_agent;
  Session *sessions;
  Session *shared;
  int last_session, last_context;
  long long isolate_id;
  Context **contexts;
  int ncontexts;
  Context *gone; /* taken out, but a call may still hold them */
  Context *collected; /* without a context: the engine freed it */
  Script **scripts;
  int nscripts;
  bool knows;        /* the scripts there are */
  bool listing;      /* it is told of older ones */
  bool tracing;      /* new code gets stops */
  double new_text; /* how much text came since somebody looked for scripts that are gone */
  Script hidden[64]; /* the numbers of the agent's own latest scripts */
  unsigned next_hidden;
  uint32_t last_hidden, last_script, failed_script;
  int hidden_scripts;
  uint32_t next_hidden_id, shown_id; /* of the engine, for scripts that are hidden and for the others */
  Message **messages;
  int nmessages;
  bool keep_messages;
  int paused_depth; /* of the stack when it paused: a session of the program itself has its own functions on top of it */
  JSValue kind_key, stack_key;
  int exception_id;
  Throw thrown;
  Made made[MAX_MADE];
  unsigned next_made;
  int quiet;  /* nothing stops the program */
  int muted;  /* messages are dropped */
  int silent; /* exceptions do not stop the program */
  Described *described; /* the entries whose text is being made */
  bool no_effect;      /* what runs may change nothing */
  bool answer_quietly; /* nor may the description of the next answer */
  const void *effect_error; /* the error for a change that was tried. Only compared */
  int last_console;
  bool restarting; /* a frame is left to be run again */
  uint32_t ntold; /* the scripts that the embedder told of */
  bool running_jobs, terminating, timed_out,
      ended,     /* something that ran was ended, and `terminating` is for what it leaves behind */
      cut_short, /* the script was ended before it began, while this message is handled */
      in_interrupt, break_now;
  bool no_memory;  /* the limit was reached and the program has not stopped yet */
  double deadline;
  Waiting *waiting;
  int dispatching; /* messages of the sessions at work, one in another */

  /* Messages arrive on another thread and are handled on the JS thread. The
     condition variable is what lets the pause loop sleep rather than spin. */
  js_mutex_t lock;
  js_cond_t cond;
  char **queue;
  void **queue_session;
  int queue_len, queue_cap;
  bool pause_pending;
  QJSCDPWaitFunc *wait;
  void *wait_opaque;
  void *session; /* shared: the token of the request at work */
  int busy;
  bool dead;

  bool paused, resumed, instrumentation_pause, returning, end_program;
  bool pause_after; /* another pause was asked for during that one */
  int paused_group, stop_flags;
  int target_group; /* a pause or a step is to end in this one, and nothing stops the others until then. 0: in any */
  JSContext *paused_ctx;
  Place *places;
  int nplaces;
  Place to_place;
  int to_depth;
  int ninstrumented, exceptions;
  StepKind step;
  int step_depth, last_depth, last_line, last_col;
  uint32_t ignore_script;
  int ignore_line, ignore_col;
  bool step_called; /* since the step began the function has called something */
  bool pause_next, pause_async, task_runs;
  const void *pause_task, *waits_for;
  const void *to_run; /* the run of a function that to_place is for, or NULL */
  int pause_depth;
  uint32_t muted_script, seen_script;
  int muted_line, muted_col, muted_func, seen_line, seen_col, seen_depth;

  AsyncStack *stacks;
  int max_stacks, nstacks;
  uint32_t next_stack;
  uint32_t *running;
  int nrunning;
  AsyncTask *tasks;
  int ntasks;
  ExternalStack *external;
  int nexternal;
  int async_depth;
};

static QJSCDPAgent *agents;

static void destroy_agent(QJSCDPAgent *agent);
static void sweep_sessions(QJSCDPAgent *agent);
static void update_armed(QJSCDPAgent *agent);

/* The agent can be freed by what it calls, and a session end: their memory goes
   when the last call has returned. */
static void enter(QJSCDPAgent *agent) { agent->busy++; }

/* Nothing is ended any more. */
static void forget_end(QJSCDPAgent *agent) {
  agent->terminating = agent->ended = false;
  update_armed(agent);
  JS_SetDebugRunEndHandler(agent->rt, NULL, NULL);
}

/* Is what was ended off the stack? */
static bool run_is_over(const QJSCDPAgent *agent) {
  return agent->ended && !agent->paused && agent->ncontexts > 0 &&
         JS_GetStackDepth(agent->contexts[0]->ctx) == 0;
}

/* False when the agent is gone with this call. */
static bool leave(QJSCDPAgent *agent) {
  if (--agent->busy != 0) return true;
  if (agent->dead) {
    destroy_agent(agent);
    return false;
  }
  if (run_is_over(agent)) forget_end(agent);
  sweep_sessions(agent);
  return true;
}

static JSValueConst *vc(JSValue *v) { return (JSValueConst *)v; }

#define JS_ThrowErrorMessage(ctx, text) JS_ThrowInternalErrorAsError(ctx, text)
#define JS_ThrowTypeErrorMessage(ctx, text) JS_ThrowTypeError(ctx, "%s", text)

static JSValue JS_ThrowInternalErrorAsError(JSContext *ctx, const char *text) {
  JSValue e = JS_NewError(ctx);
  JS_DefinePropertyValueStr(
      ctx, e, "message", JS_NewString(ctx, text),
      JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
  return JS_Throw(ctx, e);
}

static double now_ms_real(void) {
  return (double)js__hrtime_ns() / 1e6;
}

/* ---- what the parts need of each other ---- */

static Script *script_by_id(QJSCDPAgent *agent, uint32_t id);
static Context *context_of(QJSCDPAgent *agent, const JSContext *ctx);
static Session *session_by_number(
    JSContext *ctx, int number, QJSCDPAgent **pagent);
static JSValue scopes_of(QJSCDPAgent *agent, JSContext *ctx, JSValueConst v);
static void send_event(Session *s, const char *method, struct Json *params);
static JSValue run_internal(
    QJSCDPAgent *agent, JSContext *ctx, const char *text, size_t len);
static void start_timeout(QJSCDPAgent *agent, double ms);
static void stop_timeout(QJSCDPAgent *agent);
static void watch_exceptions(QJSCDPAgent *agent);
static void know_scripts(QJSCDPAgent *agent);
static void forget_known(QJSCDPAgent *agent);
static void update_tracing(QJSCDPAgent *agent);
static void let_go(Session *s);
static void set_async_depth(Session *s, int depth);
static uint32_t record_stack(
    QJSCDPAgent *agent, JSContext *ctx, const char *what, char *own, int skip);
static void begin_running(QJSCDPAgent *agent, uint32_t stack);
static void end_running(QJSCDPAgent *agent);
static JSValue private_number(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst obj, JSValueConst key);
static bool need_stack_key(QJSCDPAgent *agent, JSContext *ctx);
static void command_breakpoint(
    Session *s, JSContext *ctx, JSValueConst f, bool set, bool monitor,
    JSValueConst condition);
static void console_profile(
    QJSCDPAgent *agent, JSContext *ctx, bool start, const char *title);
static void assert_failed(QJSCDPAgent *agent, JSContext *ctx);
static void waiting_free(JSRuntime *rt, void *opaque, void *ptr);
static void *waiting_place_free(
    JSRuntime *rt, void *opaque, void *ptr, size_t size);
static void add_inspected(Session *s, JSContext *ctx, JSValueConst v);
static bool atom_is_index(JSContext *ctx, uint32_t *index, JSAtom atom);
static void forget_message_context(QJSCDPAgent *agent, Message *m);
static long long id_prefix(const Session *s);

#include "cdp-json.inc"
#include "cdp-values.inc"
#include "cdp-wasm.inc"
/* 0 leaves out the text of WebAssembly modules, 40 to 70 KB of code. DevTools then shows no source for them. */
#ifndef QJS_CDP_WASM_TEXT
#define QJS_CDP_WASM_TEXT 1
#endif
#if QJS_CDP_WASM_TEXT
#include "cdp-wat.inc"
#endif
#include "cdp-runtime.inc"
#include "cdp-debugger.inc"
#include "cdp-profiler.inc"

/* The array buffer that holds the pointer goes, and what it points to. */
static void *waiting_place_free(
    JSRuntime *rt, void *opaque, void *ptr, size_t size) {
  if (size == 0) {
    free(ptr);
    waiting_free(rt, opaque, NULL);
  }
  return NULL;
}

/* An index of an array: a number below 2^32 - 1 in its plain form. */
static bool atom_is_index(JSContext *ctx, uint32_t *index, JSAtom atom) {
  const char *s = JS_AtomToCString(ctx, atom), *p = s;
  uint64_t v = 0;
  if (!s) {
    drop_exception(ctx);
    return false;
  }
  while (*p >= '0' && *p <= '9' && v < UINT32_MAX) v = v * 10 + (uint64_t)(*p++ - '0');
  const bool is = p != s && !*p && v < UINT32_MAX && (*s != '0' || p == s + 1);
  JS_FreeCString(ctx, s);
  *index = (uint32_t)v;
  return is;
}

static void report_condition_error(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst e) {
  qjs_cdp_exception_thrown(agent, ctx, e, false);
}

/* ---- the methods ---- */

/* `params`: the name of each and a letter for its type, `!` if it has to be
   there. s string, i integer, n number, b boolean, a array, o object, l a
   location, c a CallArgument. `open`: also for a frontend that is not trusted.
   `mine`: the older interface answers it itself. */
static const struct Method {
  const char *name;
  void (*run)(Session *s, int id, const Json *params);
  const char *params;
  bool closed, theirs;
} kMethods[] = {
    {"Runtime.awaitPromise", runtime_await_promise, "promiseObjectId:s! returnByValue:b generatePreview:b"},
    {"Runtime.callFunctionOn", runtime_call_function_on,
     "functionDeclaration:s! objectId:s arguments:a silent:b returnByValue:b generatePreview:b userGesture:b awaitPromise:b executionContextId:i objectGroup:s throwOnSideEffect:b uniqueContextId:s serializationOptions:o"},
    {"Runtime.compileScript", runtime_compile_script, "expression:s! sourceURL:s! persistScript:b! executionContextId:i"},
    {"Runtime.disable", runtime_disable, "", false, true},
    {"Runtime.discardConsoleEntries", runtime_discard, ""},
    {"Runtime.enable", runtime_enable, "", false, true},
    {"Runtime.evaluate", runtime_evaluate,
     "expression:s! objectGroup:s includeCommandLineAPI:b silent:b contextId:i returnByValue:b generatePreview:b userGesture:b awaitPromise:b throwOnSideEffect:b timeout:n disableBreaks:b replMode:b allowUnsafeEvalBlockedByCSP:b uniqueContextId:s serializationOptions:o"},
    {"Runtime.getIsolateId", runtime_isolate_id, "", false, true},
    {"Runtime.getHeapUsage", runtime_heap_usage, ""},
    {"Runtime.getProperties", runtime_get_properties,
     "objectId:s! ownProperties:b accessorPropertiesOnly:b generatePreview:b nonIndexedPropertiesOnly:b"},
    {"Runtime.globalLexicalScopeNames", runtime_lexical_names, "executionContextId:i"},
    {"Runtime.queryObjects", runtime_query_objects, "prototypeObjectId:s! objectGroup:s"},
    {"Runtime.releaseObject", runtime_release_object, "objectId:s!"},
    {"Runtime.releaseObjectGroup", runtime_release_group, "objectGroup:s!"},
    {"Runtime.runIfWaitingForDebugger", runtime_run_if_waiting, "", false, true},
    {"Runtime.runScript", runtime_run_script,
     "scriptId:s! executionContextId:i objectGroup:s silent:b includeCommandLineAPI:b returnByValue:b generatePreview:b awaitPromise:b"},
    {"Runtime.setAsyncCallStackDepth", debugger_async_depth, "maxDepth:i!"},
    {"Runtime.setCustomObjectFormatterEnabled", runtime_custom_formatters, "enabled:b!", false, true},
    {"Runtime.setMaxCallStackSizeToCapture", runtime_max_stack, "size:i!", false, true},
    {"Runtime.terminateExecution", runtime_terminate, ""},
    {"Runtime.addBinding", runtime_add_binding, "name:s! executionContextId:i executionContextName:s", false, true},
    {"Runtime.removeBinding", runtime_remove_binding, "name:s!", false, true},
    {"Runtime.getExceptionDetails", runtime_exception_details, "errorObjectId:s!"},
    {"Console.enable", console_enable, "", false, true},
    {"Console.disable", console_disable, "", false, true},
    {"Console.clearMessages", answer_empty, "", false, true},
    {"Debugger.continueToLocation", debugger_continue_to, "location:l! targetCallFrames:s"},
    {"Debugger.disable", debugger_disable, ""},
    {"Debugger.enable", debugger_enable, "maxScriptsCacheSize:n"},
    {"Debugger.evaluateOnCallFrame", debugger_evaluate,
     "callFrameId:s! expression:s! objectGroup:s includeCommandLineAPI:b silent:b returnByValue:b generatePreview:b throwOnSideEffect:b timeout:n scopeNumber:i"},
    {"Debugger.getPossibleBreakpoints", debugger_possible_breakpoints, "start:l! end:l restrictToFunction:b"},
    {"Debugger.getScopeChain", debugger_scope_chain, "callFrameId:s!"},
    {"Debugger.getScriptSource", debugger_source, "scriptId:s!"},
#if QJS_CDP_WASM_TEXT
    {"Debugger.disassembleWasmModule", debugger_wasm_text, "scriptId:s!"},
    {"Debugger.nextWasmDisassemblyChunk", debugger_wasm_more, "streamId:s!"},
#endif
    {"Debugger.getWasmBytecode", debugger_wasm_bytes, "scriptId:s!"},
    {"Debugger.getStackTrace", debugger_stack_trace, "stackTraceId:o!"},
    {"Debugger.pause", debugger_pause, ""},
    {"Debugger.pauseOnAsyncCall", answer_empty, "parentStackTraceId:o!"},
    {"Debugger.removeBreakpoint", debugger_remove_breakpoint, "breakpointId:s!"},
    {"Debugger.restartFrame", debugger_restart_frame, "callFrameId:s! mode:s"},
    {"Debugger.resume", debugger_resume, "terminateOnResume:b"},
    {"Debugger.searchInContent", debugger_search, "scriptId:s! query:s! caseSensitive:b isRegex:b"},
    {"Debugger.setAsyncCallStackDepth", debugger_async_depth, "maxDepth:i!"},
    {"Debugger.setBlackboxExecutionContexts", debugger_box_contexts, "uniqueIds:a!"},
    {"Debugger.setBlackboxPatterns", debugger_box_patterns, "patterns:a! skipAnonymous:b"},
    {"Debugger.setBlackboxedRanges", debugger_box_ranges, "scriptId:s! positions:a!"},
    {"Debugger.setBreakpoint", debugger_set_breakpoint, "location:l! condition:s"},
    {"Debugger.setInstrumentationBreakpoint", debugger_instrumentation, "instrumentation:s!"},
    {"Debugger.setBreakpointByUrl", debugger_set_breakpoint_by_url,
     "lineNumber:i! url:s urlRegex:s scriptHash:s columnNumber:i condition:s"},
    {"Debugger.setBreakpointOnFunctionCall", debugger_breakpoint_on_call, "objectId:s! condition:s"},
    {"Debugger.setBreakpointsActive", debugger_breakpoints_active, "active:b!"},
    {"Debugger.setPauseOnExceptions", debugger_exceptions, "state:s!"},
    {"Debugger.setReturnValue", debugger_set_return, "newValue:c!"},
    {"Debugger.setScriptSource", debugger_set_source, "scriptId:s! scriptSource:s! dryRun:b allowTopFrameEditing:b"},
    {"Debugger.setSkipAllPauses", debugger_skip_pauses, "skip:b!"},
    {"Debugger.setVariableValue", debugger_set_variable, "scopeNumber:i! variableName:s! newValue:c! callFrameId:s!"},
    {"Debugger.stepInto", debugger_step_into, "breakOnAsyncCall:b skipList:a"},
    {"Debugger.stepOut", debugger_step_out, ""},
    {"Debugger.stepOver", debugger_step_over, "skipList:a enterRanges:a"},
    {"Profiler.disable", profiler_disable, "", true},
    {"Profiler.enable", profiler_enable, "", true},
    {"Profiler.getBestEffortCoverage", profiler_best_effort, "", true},
    {"Profiler.setSamplingInterval", profiler_interval, "interval:i!", true},
    {"Profiler.start", profiler_start, "", true},
    {"Profiler.startPreciseCoverage", profiler_start_coverage, "callCount:b detailed:b allowTriggeredUpdates:b", true},
    {"Profiler.stop", profiler_stop, "", true},
    {"Profiler.stopPreciseCoverage", profiler_stop_coverage, "", true},
    {"Profiler.takePreciseCoverage", profiler_take_coverage, "", true},
    {"HeapProfiler.addInspectedHeapObject", heap_inspected, "heapObjectId:s!", true},
    {"HeapProfiler.collectGarbage", heap_collect, "", true},
    {"HeapProfiler.disable", heap_disable, "", true},
    {"HeapProfiler.enable", heap_enable, "", true},
    {"HeapProfiler.getHeapObjectId", heap_id_of_object, "objectId:s!", true},
    {"HeapProfiler.getObjectByHeapObjectId", heap_object_by_id, "objectId:s! objectGroup:s", true},
    {"HeapProfiler.getSamplingProfile", heap_get_sampling, "", true},
    {"HeapProfiler.startSampling", heap_start_sampling,
     "samplingInterval:n stackDepth:n includeObjectsCollectedByMajorGC:b includeObjectsCollectedByMinorGC:b", true},
    {"HeapProfiler.startTrackingHeapObjects", heap_start_tracking, "trackAllocations:b", true},
    {"HeapProfiler.stopSampling", heap_stop_sampling, "", true},
    {"HeapProfiler.stopTrackingHeapObjects", heap_stop_tracking,
     "reportProgress:b treatGlobalObjectsAsRoots:b captureNumericValue:b exposeInternals:b", true},
    {"HeapProfiler.takeHeapSnapshot", heap_snapshot,
     "reportProgress:b treatGlobalObjectsAsRoots:b captureNumericValue:b exposeInternals:b", true},
    {"Schema.getDomains", schema_domains, "", true, true},
};

bool qjs_cdp_handles(const char *method) {
  for (size_t i = 0; method && i < countof(kMethods); i++)
    if (strcmp(method, kMethods[i].name) == 0) return !kMethods[i].theirs;
  return false;
}

/* What is wrong with a value of that type, or NULL. */
static const char *type_error(char type, const Json *v) {
  switch (type) {
    case 's': return v->kind == J_STRING ? NULL : "string value expected";
    case 'i':
      if (v->kind == J_RAW) {
        const double d = strtod(v->text, NULL);
        if (d == (double)(int32_t)d) return NULL;
      }
      return "int32 value expected";
    case 'n': return v->kind == J_RAW ? NULL : "double value expected";
    case 'b':
      return v->kind == J_TRUE || v->kind == J_FALSE ? NULL : "bool value expected";
    case 'a': return v->kind == J_ARRAY ? NULL : "array expected";
    default: return v->kind == J_OBJECT ? NULL : "dictionary expected";
  }
}

/* True: the request is answered. */
static bool check_params(Session *s, int id, const char *spec, const Json *params) {
  char missing[64] = "", field[80];
  const char *problem = NULL;
  while (*spec && !problem) {
    const char *colon = strchr(spec, ':');
    const int n = (int)(colon - spec);
    const char type = colon[1];
    const bool must = colon[2] == '!';
    char name[64];
    snprintf(name, sizeof(name), "%.*s", n, spec);
    spec = colon + 2 + must;
    while (*spec == ' ') spec++;
    const Json *v = json_get(params, name);
    if (!v) {
      if (must && !*missing) snprintf(missing, sizeof(missing), "%s", name);
      continue;
    }
    problem = type_error(type, v);
    snprintf(field, sizeof(field), "%s", name);
    if (problem) break;
    if (type == 'l') {
      const Json *f = json_get(v, "scriptId");
      if (!f || (problem = type_error('s', f))) {
        problem = problem ? problem : "mandatory field missing";
        snprintf(field, sizeof(field), "%.40s.scriptId", name);
      } else if (!(f = json_get(v, "lineNumber")) || (problem = type_error('i', f))) {
        problem = problem ? problem : "mandatory field missing";
        snprintf(field, sizeof(field), "%.40s.lineNumber", name);
      }
    } else if (type == 'c') {
      static const char *const names[] = {"objectId", "unserializableValue"};
      for (int i = 0; i < 2 && !problem; i++) {
        const Json *f = json_get(v, names[i]);
        if (f && (problem = type_error('s', f)))
          snprintf(field, sizeof(field), "%.40s.%s", name, names[i]);
      }
    }
  }
  if (!problem && *missing) {
    problem = "mandatory field missing";
    snprintf(field, sizeof(field), "%s", missing);
  }
  if (!problem) return false;
  char *data = text_format(
      "Failed to deserialize params.%s - BINDINGS: %s at position 0", field, problem);
  send_error_code(s, id, -32602, "Invalid parameters", data);
  free(data);
  return true;
}

static void dispatch(Session *s, const char *text, size_t len) {
  QJSCDPAgent *agent = s->agent;
  if (run_is_over(agent)) forget_end(agent);
  know_scripts(agent);
  Json *m = json_parse(text, len);
  if (!m || m->kind != J_OBJECT) {
    /* nobody can be told which request this was */
    Json *e = json_object(), *a = json_object();
    json_set_int(e, "code", -32700);
    json_set_string(e, "message", m ? "Message must be an object" : "Message must be a valid JSON");
    json_set(a, "error", e);
    if (!s->shared) send_message(s, a, true);
    else json_free(a);
    json_free(m);
    return;
  }
  const Json *number = json_get(m, "id"), *params = json_get(m, "params");
  const char *name = json_get_string(m, "method");
  const int id = json_get_int(m, "id", 0);
  if (!number || number->kind != J_RAW) {
    send_error_code(s, 0, -32600, "Message must have integer 'id' property", NULL);
  } else if (!name) {
    send_error_code(s, id, -32600, "Message must have string 'method' property", NULL);
  } else {
    const struct Method *found = NULL;
    char *theirs = NULL;
    for (size_t i = 0; i < countof(kMethods); i++)
      if (strcmp(name, kMethods[i].name) == 0) found = &kMethods[i];
    if (!found && s->agent->client.other_method) {
      char *in = params ? json_print(params, NULL) : NULL;
      QJSCDPAgent *agent = s->agent;
      theirs = agent->client.other_method(agent->client.opaque, agent->shared ? agent->session : s->handle, name, in);
      free(in);
    }
    if (found && ((found->closed && !s->trusted) || (found->theirs && s->shared))) found = NULL;
    if (theirs) {
      Json *r = json_parse(theirs, strlen(theirs));
      free(theirs);
      if (r && r->kind == J_OBJECT) {
        send_result(s, id, r);
      } else {
        json_free(r);
        send_error_code(s, id, -32603, "Internal error", NULL);
      }
    } else if (!found) {
      char *what = text_format("'%s' wasn't found", name);
      /* another agent of the shared frontends may know it */
      if (!s->shared || strchr(name, '.') == NULL)
        send_error_code(s, id, -32601, what ? what : "", NULL);
      free(what);
    } else if (!check_params(s, id, found->params, params)) {
      found->run(s, id, params);
    }
  }
  json_free(m);
}

static void handle_message(
    QJSCDPAgent *agent, void *from, const char *json, size_t len) {
  Session *s = agent->shared;
  if (!s) {
    for (s = agent->sessions; s; s = s->next)
      if (s == from && !s->dead) break;
    if (!s) return;
    dispatch(s, json, len);
    return;
  }
  void *outer = agent->session, *asker = s->asker;
  agent->session = s->asker = from;
  dispatch(s, json, len);
  if (agent->dead) return;
  s->asker = asker;
  agent->session = outer;
}

/* ---- agents ---- */

/* The engine frees a context, so no value of it is held here. */
static void on_context_freed(const JSContext *ctx, void *opaque) {
  QJSCDPAgent *agent = opaque;
  for (int i = 0; i < agent->ncontexts; i++) {
    Context *c = agent->contexts[i];
    if (c->ctx != ctx) continue;
    memmove(agent->contexts + i, agent->contexts + i + 1,
            sizeof(Context *) * (size_t)(--agent->ncontexts - i));
    c->ctx = NULL;
    c->next_gone = agent->collected;
    agent->collected = c;
    return;
  }
}

QJSCDPAgent *qjs_cdp_new_agent(JSRuntime *rt, const QJSCDPClient *client) {
  static _Atomic long long last_isolate; /* agents of other threads count too */
  QJSCDPAgent *agent = calloc(1, sizeof(*agent));
  if (!agent) return NULL;
  agent->rt = rt;
  agent->client = *client;
  agent->isolate_id = client->isolate_id ? client->isolate_id : ++last_isolate;
  agent->kind_key = agent->stack_key = JS_UNDEFINED;
  agent->thrown.value = JS_UNINITIALIZED;
  agent->keep_messages = true;
  agent->max_stacks = MAX_ASYNC_STACKS;
  /* else nothing is done before a frontend asks for something: what the agent needs then the runtime remembers */
  agent->knows = !JS_KeepsScripts(rt);
  agent->tracing = agent->knows && !client->stops_on_demand;
  js_mutex_init(&agent->lock);
  js_cond_init(&agent->cond);
  agent->next_agent = agents;
  agents = agent;
  JS_SetDebugScriptHandler(rt, on_script, agent);
  JS_SetDebugInterruptHandler(rt, on_interrupt, agent);
  JS_SetDebugMemoryHandler(rt, on_memory, agent);
  JS_SetDebugContextHandler(rt, on_context_freed, agent);
  return agent;
}

static void free_context(QJSCDPAgent *agent, Context *c) {
  for (int i = 0; i < c->nlast; i++) JS_FreeValueRT(agent->rt, c->last[i].value);
  free(c->last);
  json_free(c->counters);
  free(c->name);
  free(c->origin);
  free(c->unique);
  free(c->aux);
  free(c);
}

static void sweep_contexts(QJSCDPAgent *agent) {
  Context *c;
  while (agent->dead && (c = agent->collected) != NULL) {
    agent->collected = c->next_gone;
    free_context(agent, c);
  }
  while ((c = agent->gone) != NULL) {
    JSContext *ctx = c->ctx;
    agent->gone = c->next_gone;
    free_context(agent, c);
    JS_FreeContext(ctx);
  }
}

int qjs_cdp_context_created(
    QJSCDPAgent *agent, JSContext *ctx, const QJSCDPContextInfo *info) {
  static _Atomic long long last_unique;
  if (agent->dead || JS_GetRuntime(ctx) != agent->rt) return 0;
  Context *c = calloc(1, sizeof(*c));
  if (!c || !grow(&agent->contexts, agent->ncontexts, sizeof(Context *))) {
    free(c);
    return 0;
  }
  c->ctx = ctx;
  c->id = info->id ? info->id : ++agent->last_context;
  c->group = info->group;
  c->name = copy_string(info->name ? info->name : "");
  c->origin = copy_string(info->origin ? info->origin : "");
  c->aux = info->aux_data ? copy_string(info->aux_data) : NULL;
  c->unique = text_format("%lld.%lld", agent->isolate_id, ++last_unique);
  c->counters = json_object();
  if (JS_IsUndefined(agent->kind_key)) {
    agent->kind_key = JS_NewPrivateSymbol(ctx, "kind");
    if (JS_IsException(agent->kind_key)) {
      drop_exception(ctx);
      agent->kind_key = JS_UNDEFINED;
    }
  }
  if (!c->name || !c->origin || !c->unique || JS_IsUndefined(agent->kind_key)) {
    free_context(agent, c);
    return 0;
  }
  agent->contexts[agent->ncontexts++] = c;
  if (agent->tracing) JS_SetDebugTraceHandler(ctx, on_statement, agent);
#if QJS_EMBED
  if (agent->ncontexts == 1) JS_TellOfScripts(ctx, on_script, agent);
#endif
  update_armed(agent);
  watch_exceptions(agent);
  enter(agent);
  const int id = c->id;
  EACH_SESSION(s, agent, c->group) {
    if (s->shared) continue;
    add_bindings_to(s, c);
    report_context(s, c);
  }
  if (agent->knows) JS_ListKeptScripts(ctx, on_script, agent);
  leave(agent);
  return id;
}

void qjs_cdp_make_stops(QJSCDPAgent *agent) {
  if (agent->tracing || agent->dead) return;
  agent->tracing = true;
  for (int i = 0; i < agent->ncontexts; i++)
    JS_SetDebugTraceHandler(agent->contexts[i]->ctx, on_statement, agent);
  update_armed(agent);
}

void qjs_cdp_contexts_collected(QJSCDPAgent *agent) {
  Context *c;
  enter(agent);
  while (!agent->dead && (c = agent->collected) != NULL) {
    agent->collected = c->next_gone;
    EACH_SESSION(s, agent, c->group) {
      if (s->shared || !s->runtime_enabled || !reported(s, c->id)) continue;
      Json *p = json_object();
      json_set_int(p, "executionContextId", c->id);
      json_set_string(p, "executionContextUniqueId", c->unique);
      send_event(s, "Runtime.executionContextDestroyed", p);
    }
    free_context(agent, c);
  }
  leave(agent);
}

static void unhook(JSContext *ctx) {
  JS_SetDebugTraceHandler(ctx, NULL, NULL);
  JS_SetDebugExceptionHandler(ctx, NULL, NULL);
  JS_SetDebugErrorHandler(ctx, NULL, NULL);
}

/* Takes the context out. With `tell` its frontends hear of it. */
static void drop_context(QJSCDPAgent *agent, Context *c, bool tell) {
  JSContext *ctx = JS_DupContext(c->ctx);
  enter(agent);
  unhook(ctx);
  JS_DropDebugStops(ctx);
  for (int i = 0; i < agent->ncontexts; i++)
    if (agent->contexts[i] == c) {
      memmove(agent->contexts + i, agent->contexts + i + 1,
              sizeof(Context *) * (size_t)(--agent->ncontexts - i));
      break;
    }
  for (int i = 0; i < agent->nmessages; i++)
    if (agent->messages[i]->ctx == ctx) forget_message_context(agent, agent->messages[i]);
  EACH_SESSION(s, agent, c->group) {
    release_context_objects(s, c->id);
    if (tell && !s->shared && s->runtime_enabled && reported(s, c->id)) {
      Json *p = json_object();
      json_set_int(p, "executionContextId", c->id);
      json_set_string(p, "executionContextUniqueId", c->unique);
      send_event(s, "Runtime.executionContextDestroyed", p);
    }
  }
  answer_lost(agent, ctx, true);
  c->next_gone = agent->gone;
  agent->gone = c;
  leave(agent);
}

void qjs_cdp_remove_context(QJSCDPAgent *agent, JSContext *ctx) {
  Context *c = agent->dead ? NULL : context_of(agent, ctx);
  if (c) drop_context(agent, c, true);
}

void qjs_cdp_reset_group(QJSCDPAgent *agent, int group) {
  if (agent->dead) return;
  enter(agent);
  for (int i = agent->nmessages - 1; i >= 0; i--)
    if (agent->messages[i]->group == group) drop_first_message(agent, i);
  for (int i = agent->ncontexts - 1; i >= 0; i--)
    if (i < agent->ncontexts && agent->contexts[i]->group == group)
      drop_context(agent, agent->contexts[i], false);
  for (int i = agent->nscripts - 1; i >= 0; i--)
    if (agent->scripts[i]->group == group) {
      free_script(agent->scripts[i]);
      memmove(agent->scripts + i, agent->scripts + i + 1,
              sizeof(Script *) * (size_t)(--agent->nscripts - i));
    }
  EACH_SESSION(s, agent, group) {
    remove_places(s, NULL);
    json_free(s->box_ranges);
    s->box_ranges = NULL;
    reset_boxes(s);
    s->nreported = 0;
    while (s->nobjs) forget_object(s, s->nobjs - 1);
    if (s->runtime_enabled) send_event(s, "Runtime.executionContextsCleared", NULL);
  }
  leave(agent);
}

/* ---- sessions ---- */

static Session *new_session(QJSCDPAgent *agent, int group, void *handle, bool trusted) {
  Session *s = calloc(1, sizeof(*s)), **end = &agent->sessions;
  if (!s) return NULL;
  s->agent = agent;
  s->group = group;
  s->handle = handle;
  s->trusted = trusted;
  s->number = ++agent->last_session;
  s->stack_size = -1;
  s->breakpoints_active = true;
  s->cache_size = INFINITY;
  s->sampling_interval = 1000;
  s->bindings = json_array();
  while (*end) end = &(*end)->next;
  *end = s;
  return s;
}

static void restore_session(Session *s, const Json *state) {
  const Json *list = json_get(state, "bindings");
  if (list) {
    json_free(s->bindings);
    s->bindings = json_copy(list);
  }
  if (json_is_true(state, "runtime")) {
    send_event(s, "Runtime.executionContextsCleared", NULL);
    runtime_enable(s, -1, NULL);
    s->custom_formatters = json_is_true(state, "formatters");
    s->stack_size = json_get_int(state, "stackSize", 200);
    for (int i = 0; i < s->agent->ncontexts; i++)
      if (s->agent->contexts[i]->group == s->group) add_bindings_to(s, s->agent->contexts[i]);
  }
  list = json_get(state, "breakpoints");
  for (const Json *e = list ? list->first : NULL; e; e = e->next) {
    Breakpoint *b = calloc(1, sizeof(*b));
    const char *id = json_get_string(e, "id"), *hint = json_get_string(e, "hint"),
               *condition = json_get_string(e, "condition");
    if (!b || !id || find_breakpoint(s, id, NULL) ||
        !grow(&s->bps, s->nbps, sizeof(Breakpoint *))) {
      free(b);
      continue;
    }
    b->id = copy_string(id);
    b->type = json_get_int(e, "type", BP_URL);
    b->selector = copy_string(json_text_of(json_get(e, "selector")));
    b->condition = condition && *condition ? copy_string(condition) : NULL;
    b->line = json_get_int(e, "line", 0);
    b->col = json_get_int(e, "col", 0);
    b->hint = hint ? copy_string(hint) : NULL;
    b->prefix = json_get_int(e, "prefix", -1);
    b->prefix_hash = (uint32_t)json_get_double(e, "prefixHash", 0);
    s->bps[s->nbps++] = b;
  }
  if (json_is_true(state, "debugger")) {
    const char *pattern = json_get_string(state, "boxPattern");
    s->box_pattern = pattern ? copy_string(pattern) : NULL;
    s->box_anonymous = json_is_true(state, "boxAnonymous");
    s->agent->exceptions = json_get_int(state, "exceptions", 0) & 3;
    s->skip_pauses = json_is_true(state, "skipPauses");
    s->breakpoints_active = json_get_bool(state, "active", true);
    start_debugger(s);
    set_async_depth(s, json_get_int(state, "asyncDepth", 0));
  }
  if (json_is_true(state, "heap")) send_event(s, "HeapProfiler.resetProfiles", NULL);
  if (json_is_true(state, "profiler")) {
    s->profiler_enabled = true;
    if (json_is_true(state, "recording")) s->own_recording = start_recording(s);
  }
  if (json_is_true(state, "console")) s->console_enabled = true;
}

QJSCDPSession *qjs_cdp_connect(
    QJSCDPAgent *agent, int group, void *handle, const char *state,
    bool trusted) {
  if (agent->dead) return NULL;
  Session *s = new_session(agent, group, handle, trusted);
  Json *saved = s && state && *state ? json_parse(state, strlen(state)) : NULL;
  if (saved) {
    enter(agent);
    restore_session(s, saved);
    leave(agent);
  }
  json_free(saved);
  if (s) watch_exceptions(agent);
  return s;
}

static Json *breakpoint_state(const Session *s) {
  Json *list = json_array();
  for (int i = 0; i < s->nbps; i++) {
    const Breakpoint *b = s->bps[i];
    Json *e = json_object();
    json_set_string(e, "id", b->id);
    json_set_int(e, "type", b->type);
    json_set_string(e, "selector", b->selector);
    json_set_int(e, "line", b->line);
    json_set_int(e, "col", b->col);
    if (b->condition) json_set_string(e, "condition", b->condition);
    if (b->hint) {
      json_set_string(e, "hint", b->hint);
      json_set_int(e, "prefix", b->prefix);
      json_set_int(e, "prefixHash", b->prefix_hash);
    }
    json_push(list, e);
  }
  return list;
}

char *qjs_cdp_session_state(QJSCDPSession *s) {
  Json *j = json_object();
  json_set_bool(j, "runtime", s->runtime_enabled);
  json_set_bool(j, "formatters", s->custom_formatters);
  json_set_int(j, "stackSize", s->stack_size);
  json_set(j, "bindings", json_copy(s->bindings));
  json_set_bool(j, "console", s->console_enabled);
  json_set_bool(j, "debugger", s->debugger_enabled);
  json_set(j, "breakpoints", breakpoint_state(s));
  json_set_int(j, "exceptions", s->agent->exceptions);
  json_set_bool(j, "skipPauses", s->skip_pauses);
  json_set_bool(j, "active", s->breakpoints_active);
  json_set_int(j, "asyncDepth", s->async_depth);
  if (s->box_pattern) json_set_string(j, "boxPattern", s->box_pattern);
  json_set_bool(j, "boxAnonymous", s->box_anonymous);
  json_set_bool(j, "profiler", s->profiler_enabled);
  json_set_bool(j, "recording", s->own_recording != 0);
  json_set_bool(j, "heap", s->heap_enabled);
  char *text = json_print(j, NULL);
  json_free(j);
  return text;
}

static void forget_inspected(Session *s) {
  while (s->ninspected) {
    s->ninspected--;
    JS_FreeValueRT(s->agent->rt, s->inspected[s->ninspected]);
    JS_FreeContext(s->inspected_ctx[s->ninspected]);
  }
}

/* What the console calls $0 to $4. */
static void add_inspected(Session *s, JSContext *ctx, JSValueConst v) {
  if (s->ninspected == (int)countof(s->inspected)) {
    s->ninspected--;
    JSValue old = s->inspected[s->ninspected];
    JSContext *of = s->inspected_ctx[s->ninspected];
    JS_FreeValue(of, old);
    JS_FreeContext(of);
  }
  memmove(s->inspected + 1, s->inspected, sizeof(JSValue) * (size_t)s->ninspected);
  memmove(s->inspected_ctx + 1, s->inspected_ctx, sizeof(JSContext *) * (size_t)s->ninspected);
  s->inspected[0] = JS_DupValue(ctx, v);
  s->inspected_ctx[0] = JS_DupContext(ctx);
  s->ninspected++;
}

void qjs_cdp_add_inspected(QJSCDPSession *s, JSContext *ctx, JSValueConst v) {
  if (!s->dead) add_inspected(s, ctx, v);
}

/* Everything it holds of the program goes; the struct stays for those who are
   working with it. */
void qjs_cdp_wait_for(QJSCDPSession *s) { s->holds = true; }

/* The program goes on when the last session that it waits for lets it. */
static void let_go(Session *s) {
  QJSCDPAgent *agent = s->agent;
  s->holds = false;
  for (const Session *e = agent->sessions; e; e = e->next)
    if (!e->dead && e->holds && e->group == s->group) return;
  if (agent->client.run_if_waiting)
    agent->client.run_if_waiting(agent->client.opaque, s->group);
}

static void close_session(Session *s) {
  QJSCDPAgent *agent = s->agent;
  if (s->dead) return;
  if (s->holds) let_go(s);
  if (s->coverage) stop_coverage(s);
  stop_heap_profiler(s);
  stop_profiler(s);
  stop_debugger(s);
  runtime_disable(s, -1, NULL);
  set_async_depth(s, 0);
  s->dead = true;
  for (Waiting *w = agent->waiting, *next; w; w = next) {
    next = w->next;
    if (w->session == s) waiting_done(w);
  }
  while (s->nobjs) forget_object(s, s->nobjs - 1);
  forget_shown(s);
  forget_inspected(s);
  for (int i = 0; i < s->ncompiled; i++) {
    JS_FreeValueRT(agent->rt, s->compiled[i].func);
    JS_FreeContext(s->compiled[i].ctx);
  }
  s->ncompiled = 0;
  watch_exceptions(agent);
  forget_known(agent);
}

static void free_session(Session *s) {
  json_free(s->bindings);
  json_free(s->active);
  json_free(s->placed);
  json_free(s->box_cache);
  free(s->objs);
  free(s->reported);
  free(s->compiled);
  free(s->bps);
  free(s->texts);
  free(s->profiles);
  free(s);
}

static void sweep_sessions(QJSCDPAgent *agent) {
  sweep_contexts(agent);
  for (Session **p = &agent->sessions; *p;) {
    Session *s = *p;
    if (!s->dead) {
      p = &s->next;
      continue;
    }
    *p = s->next;
    free_session(s);
  }
}

void qjs_cdp_disconnect(QJSCDPSession *s) {
  QJSCDPAgent *agent = s->agent;
  enter(agent);
  close_session(s);
  leave(agent);
}

void qjs_cdp_stop(QJSCDPSession *s) {
  QJSCDPAgent *agent = s->agent;
  enter(agent);
  stop_debugger(s);
  s->stopping = true;
  leave(agent);
}

void qjs_cdp_dispatch(QJSCDPSession *s, const char *json, size_t len) {
  QJSCDPAgent *agent = s->agent;
  if (agent->dead || s->dead) return;
  enter(agent);
  answer_lost(agent, NULL, false);
  agent->cut_short = false;
  agent->dispatching++;
  dispatch(s, json, len);
  if (--agent->dispatching == 0 && !agent->dead) answer_lost(agent, NULL, false);
  leave(agent);
}

/* ---- pauses the host asks for ---- */

static Json *parse_details(const char *text) {
  return text && *text ? json_parse(text, strlen(text)) : NULL;
}

void qjs_cdp_schedule_pause(QJSCDPSession *s, const char *reason, const char *details) {
  if (s->dead || !s->debugger_enabled || !can_pause(s) || s->agent->paused || !s->breakpoints_active) return;
  if (!s->reasons || !s->reasons->first) ask_next_call(s->agent, s->group);
  if (!s->reasons) s->reasons = json_array();
  add_reason(s->reasons, reason, parse_details(details));
}

void qjs_cdp_cancel_pause(QJSCDPSession *s) {
  if (s->dead || s->agent->paused || !s->reasons) return;
  Json *last = s->reasons->last, *before = NULL;
  for (Json *e = s->reasons->first; e && e != last; e = e->next) before = e;
  if (last) {
    if (before) before->next = NULL;
    else s->reasons->first = NULL;
    s->reasons->last = before;
    json_free(last);
  }
  if (!s->reasons->first) {
    json_free(s->reasons);
    s->reasons = NULL;
    s->agent->pause_next = false;
    s->agent->target_group = 0;
    update_armed(s->agent);
  }
}

void qjs_cdp_break_program(QJSCDPSession *s, JSContext *ctx, const char *reason, const char *details) {
  QJSCDPAgent *agent = s->agent;
  const Context *c = context_of(agent, ctx);
  JSDebugFrameInfo f;
  if (s->dead || !c || !s->debugger_enabled || !can_pause(s) || !may_pause(agent, c->group)) return;
  if (!program_frame(ctx, &f) || is_muted(agent, &f) || stack_in_box(agent, ctx, c->group, true)) return;
  enter(agent);
  /* what was asked for before is for a pause of its own, later */
  Json *others = s->reasons;
  s->reasons = json_array();
  add_reason(s->reasons, reason, parse_details(details));
  const int why = agent->step != STEP_NONE ? WHY_STEP : 0;
  forget_step(agent);
  const bool end = pause_here(agent, ctx, c->group, why, JS_UNDEFINED, false, false);
  json_free(s->reasons);
  s->reasons = NULL;
  if (s->dead || !s->debugger_enabled) {
    json_free(others);
  } else if (others) {
    s->reasons = others;
    if (others->first) ask_next_call(agent, s->group);
  }
  if (end) {
    if (!agent->restarting) agent->terminating = true;
    JS_RequestDebugInterrupt(agent->rt);
  }
  leave(agent);
}

const char *qjs_cdp_script_url(QJSCDPAgent *agent, uint32_t id) {
  const Script *k = script_by_id(agent, id);
  return k ? script_url(agent, k) : NULL;
}

bool qjs_cdp_is_paused(QJSCDPAgent *agent) { return agent->paused; }

void qjs_cdp_set_skip_pauses(QJSCDPSession *s, bool skip) { s->skip_by_host = skip; }

/* ---- exceptions nobody caught ---- */

int qjs_cdp_exception_thrown(
    QJSCDPAgent *agent, JSContext *ctx, JSValueConst exception, bool in_promise) {
  Context *c = agent->dead ? NULL : context_of(agent, ctx);
  Message *m = c && !agent->muted ? calloc(1, sizeof(*m)) : NULL;
  Json *text;
  if (!m) return 0;
  /* what a program that is being ended still rejects is not its own doing */
  if (agent->terminating && JS_GetStackDepth(ctx) > 0 && !run_is_over(agent)) {
    free(m);
    return 0;
  }
  enter(agent);
  m->kind = MESSAGE_EXCEPTION;
  m->type = "error";
  m->time = now_ms(agent);
  m->group = c->group;
  m->context = c->id;
  m->ctx = JS_DupContext(ctx);
  m->args = malloc(sizeof(JSValue));
  if (m->args) m->args[m->nargs++] = JS_DupValue(ctx, exception);
  const int id = m->exception_id = ++agent->exception_id;
  /* a promise is rejected where the program is now, if nothing was thrown for that */
  if (!JS_IsError(exception) &&
      (JS_IsUninitialized(agent->thrown.value) || !JS_IsSameValue(ctx, agent->thrown.value, exception)))
    remember_throw(agent, ctx, exception, true);
  const char *const uncaught = in_promise ? "Uncaught (in promise)" : "Uncaught";
  if (agent->client.message_in_text) {
    text = exception_text(agent, ctx, exception);
    char *all = text_format("%s %s", uncaught, json_text_of(text));
    m->text = json_string(all);
    free(all);
    json_free(text);
  } else {
    m->text = json_string(uncaught);
  }
  if (exception_place(agent, ctx, exception, true, &m->script_id, &m->line, &m->col, &m->trace)) {
    const Json *frames = json_get(m->trace, "callFrames");
    if (frames && frames->first) {
      m->url = json_copy(json_get(frames->first, "url"));
      if (json_get_int(frames->first, "scriptId", 0) == m->script_id) m->script_id = 0; /* the stack says it */
    } else {
      const Script *k = script_by_id(agent, (uint32_t)m->script_id);
      if (k) m->url = json_string(script_url(agent, k));
    }
  } else if (agent->failed_script) {
    const Script *k = script_by_id(agent, agent->failed_script);
    m->script_id = (int)agent->failed_script;
    m->line = m->col = 1;
    if (k) m->url = json_string(script_url(agent, k));
  }
  if (agent->client.exception_data) {
    char *data = agent->client.exception_data(agent->client.opaque, ctx, exception);
    if (data) m->details = json_parse(data, strlen(data));
    free(data);
  }
  agent->failed_script = 0;
  add_message(agent, m);
  leave(agent);
  return id;
}

void qjs_cdp_exception_revoked(
    QJSCDPAgent *agent, JSContext *ctx, int id, const char *reason) {
  const Context *c = agent->dead ? NULL : context_of(agent, ctx);
  Message *m = c ? calloc(1, sizeof(*m)) : NULL;
  if (!m) return;
  m->kind = MESSAGE_REVOKED;
  m->type = "error";
  m->time = now_ms(agent);
  m->group = c->group;
  m->exception_id = id;
  m->text = json_string(reason);
  add_message(agent, m);
}

/* ---- stacks of other programs ---- */

QJSCDPStackId qjs_cdp_store_stack(QJSCDPAgent *agent, JSContext *ctx, const char *what) {
  QJSCDPStackId id = {0, "", false};
  const Context *c = agent->dead ? NULL : context_of(agent, ctx);
  if (!c || !agent->async_depth) return id;
  id.id = record_stack(agent, ctx, NULL, copy_string(what ? what : ""), 0);
  snprintf(id.debugger, sizeof(id.debugger), "%lld.%d", agent->isolate_id, c->group);
  if (agent->pause_async) {
    agent->pause_async = false;
    agent->step = STEP_NONE;
    agent->target_group = 0;
    update_armed(agent);
    id.should_pause = true;
  }
  return id;
}

void qjs_cdp_external_task_started(QJSCDPAgent *agent, const QJSCDPStackId *id) {
  if (agent->dead || !id->id || !agent->async_depth) return;
  if (grow(&agent->external, agent->nexternal, sizeof(ExternalStack))) {
    ExternalStack *e = &agent->external[agent->nexternal++];
    e->id = id->id;
    snprintf(e->debugger, sizeof(e->debugger), "%s", id->debugger);
    begin_running(agent, 0);
    e->running = agent->nrunning;
  }
  if (id->should_pause) {
    agent->pause_task = agent;
    agent->task_runs = true;
    agent->pause_depth = agent->ncontexts ? JS_GetStackDepth(agent->contexts[0]->ctx) : 0;
    update_armed(agent);
  }
}

void qjs_cdp_external_task_finished(QJSCDPAgent *agent, const QJSCDPStackId *id) {
  if (agent->dead || !agent->nexternal) return;
  agent->nexternal--;
  end_running(agent);
  if (id->should_pause) end_task(agent, agent);
}

/* ---- the older interface: one session that all frontends share ---- */

static void send_old(void *opaque, void *handle, const char *json, size_t len) {
  QJSCDPAgent *agent = opaque;
  agent->old_send(agent->old_opaque, handle, json, len);
}

QJSCDPAgent *qjs_cdp_new(
    JSContext *ctx, int execution_context_id, QJSCDPSendFunc *send,
    void *send_opaque) {
  QJSCDPClient client = {0};
  client.send = send_old;
  QJSCDPAgent *agent = qjs_cdp_new_agent(JS_GetRuntime(ctx), &client);
  if (!agent) return NULL;
  agent->client.opaque = agent;
  agent->old_send = send;
  agent->old_opaque = send_opaque;
  agent->keep_messages = false;
  agent->shared = new_session(agent, 0, NULL, true);
  if (agent->shared) agent->shared->shared = true;
  if (!agent->shared || !qjs_cdp_add_context(agent, ctx, execution_context_id)) {
    qjs_cdp_free(agent);
    return NULL;
  }
  return agent;
}

bool qjs_cdp_add_context(QJSCDPAgent *agent, JSContext *ctx, int id) {
  if (agent->dead) return false;
  Context *c = context_of(agent, ctx);
  if (c) {
    c->id = id;
    return true;
  }
  QJSCDPContextInfo info = {0};
  info.id = id;
  const int last = agent->last_context;
  qjs_cdp_context_created(agent, ctx, &info);
  agent->last_context = last;
  c = context_of(agent, ctx);
  if (c) c->id = id;
  return c != NULL;
}

void qjs_cdp_free(QJSCDPAgent *agent) {
  if (!agent || agent->dead) return;
  enter(agent);
  for (int i = 0; i < agent->ncontexts; i++) unhook(agent->contexts[i]->ctx);
  JS_SetDebugScriptHandler(agent->rt, NULL, NULL);
  JS_SetDebugRunEndHandler(agent->rt, NULL, NULL);
  JS_SetDebugInterruptHandler(agent->rt, NULL, NULL);
  JS_SetDebugMemoryHandler(agent->rt, NULL, NULL);
  JS_SetDebugContextHandler(agent->rt, NULL, NULL);
  JS_RestoreMemoryLimit(agent->rt);
  JS_SetDebugPromiseHook(agent->rt, NULL, NULL);
  for (Session *s = agent->sessions; s; s = s->next) close_session(s);
  agent->dead = true;
  while (agent->waiting) waiting_done(agent->waiting);
  while (agent->nmessages) drop_first_message(agent, agent->nmessages - 1);
  forget_throw(agent);
  for (int i = 0; i < MAX_MADE; i++) json_free(agent->made[i].trace);
  sweep_contexts(agent);
  while (agent->ncontexts) free_context(agent, agent->contexts[--agent->ncontexts]);
  JS_FreeValueRT(agent->rt, agent->stack_key);
  JS_FreeValueRT(agent->rt, agent->kind_key);
  agent->stack_key = agent->kind_key = JS_UNDEFINED;
  for (QJSCDPAgent **p = &agents; *p; p = &(*p)->next_agent)
    if (*p == agent) {
      *p = agent->next_agent;
      break;
    }
  js_mutex_lock(&agent->lock);
  agent->resumed = true;
  js_cond_broadcast(&agent->cond);
  js_mutex_unlock(&agent->lock);
  leave(agent);
}

static void destroy_agent(QJSCDPAgent *agent) {
  sweep_sessions(agent);
  for (int i = 0; i < agent->nscripts; i++) free_script(agent->scripts[i]);
  for (int i = 0; i < agent->nplaces; i++) {
    free(agent->places[i].bp);
    free(agent->places[i].condition);
  }
  for (int i = 0; i < agent->queue_len; i++) free(agent->queue[i]);
  for (int i = 0; agent->stacks && i < MAX_ASYNC_STACKS; i++) drop_stack(&agent->stacks[i]);
  free(agent->stacks);
  free(agent->running);
  free(agent->tasks);
  free(agent->external);
  free(agent->contexts);
  free(agent->messages);
  free(agent->scripts);
  free(agent->places);
  free(agent->queue);
  free(agent->queue_session);
  js_cond_destroy(&agent->cond);
  js_mutex_destroy(&agent->lock);
  free(agent);
}

void qjs_cdp_send_message(
    QJSCDPAgent *agent, void *session, const char *json, size_t len) {
  char *copy = malloc(len + 1);
  if (copy) {
    memcpy(copy, json, len);
    copy[len] = '\0';
  }
  js_mutex_lock(&agent->lock);
  if (copy && agent->queue_len == agent->queue_cap) {
    const size_t cap = agent->queue_cap ? (size_t)agent->queue_cap * 2 : 8;
    char **q = realloc(agent->queue, sizeof(char *) * cap);
    void **s = q ? realloc(agent->queue_session, sizeof(void *) * cap) : NULL;
    if (q) agent->queue = q;
    if (s) {
      agent->queue_session = s;
      agent->queue_cap = (int)cap;
    } else {
      free(copy);
      copy = NULL;
    }
  }
  if (copy) {
    agent->queue_session[agent->queue_len] = session;
    agent->queue[agent->queue_len++] = copy;
  }
  js_cond_broadcast(&agent->cond);
  js_mutex_unlock(&agent->lock);
}

void qjs_cdp_poll(QJSCDPAgent *agent) {
  if (agent->dead) return;
  enter(agent);
  answer_lost(agent, NULL, false);
  while (!agent->dead) {
    void *session = NULL;
    js_mutex_lock(&agent->lock);
    char *msg = take_message(agent, &session);
    js_mutex_unlock(&agent->lock);
    if (!msg) break;
    handle_message(agent, session, msg, strlen(msg));
    free(msg);
  }
  leave(agent);
}

void qjs_cdp_console_message_in(
    QJSCDPAgent *agent, JSContext *ctx, const char *type, const JSValue *args,
    int count) {
  if (agent->dead || !context_of(agent, ctx)) return;
  enter(agent);
  Session *s = agent->shared;
  const bool on = s && s->runtime_enabled;
  if (s) s->runtime_enabled = true;
  console_message(
      agent, ctx, type ? type : "log", count, (JSValueConst *)args,
      s ? NULL : stack_trace(agent, ctx, 0, trace_limit(agent), true), NULL);
  if (s) s->runtime_enabled = on;
  leave(agent);
}

void qjs_cdp_console_message(
    QJSCDPAgent *agent, const char *type, const JSValue *args, int count) {
  if (agent->ncontexts != 0)
    qjs_cdp_console_message_in(agent, agent->contexts[0]->ctx, type, args, count);
}

/* The engine has told of everything it compiled. What came as bytecode has no
   source yet, and what was built without a debugger's marks nobody told of. */
uint32_t qjs_cdp_script_loaded_in(
    QJSCDPAgent *agent, JSContext *ctx, const char *url, const char *source) {
  const Context *c = agent->dead ? NULL : context_of(agent, ctx);
  if (!c) return 0;
  know_scripts(agent);
  const char *name = url ? url : "", *text = source ? source : "";
  const size_t len = strlen(text);
  for (int i = agent->nscripts - 1; i >= 0; i--) {
    Script *k = agent->scripts[i];
    if (k->context != c->id || (strcmp(k->name, name) != 0 && strcmp(k->url, name) != 0)) continue;
    if (k->bytecode && len) {
      free(k->source);
      k->source = copy_string(text);
      k->len = k->source ? len : 0;
      k->bytecode = false;
      k->told = true;
      *k->hash = 0;
      measure_script(k);
      return k->id;
    }
    if (k->len == len && memcmp(k->source, text, len) == 0) return k->id;
  }
  JSDebugScript info = {0};
  info.id = FIRST_TOLD_SCRIPT + ++agent->ntold;
  info.ctx = ctx;
  info.source = text;
  info.source_len = len;
  info.filename = name;
  info.line = info.col = 1;
  on_script(&info, agent);
  return info.id;
}

uint32_t qjs_cdp_script_loaded(
    QJSCDPAgent *agent, const char *url, const char *source) {
  return agent->ncontexts != 0 ? qjs_cdp_script_loaded_in(agent, agent->contexts[0]->ctx, url, source) : 0;
}

char *qjs_cdp_export_state(QJSCDPAgent *agent) {
  return agent->shared ? qjs_cdp_session_state(agent->shared) : NULL;
}

void qjs_cdp_import_state(QJSCDPAgent *agent, const char *json) {
  Json *state = json && !agent->dead ? json_parse(json, strlen(json)) : NULL;
  if (state && agent->shared) {
    enter(agent);
    restore_session(agent->shared, state);
    leave(agent);
  }
  json_free(state);
}

bool qjs_cdp_debugger_enabled(QJSCDPAgent *agent) {
  return agent->shared && agent->shared->debugger_enabled;
}

void qjs_cdp_set_debugger_enabled(QJSCDPAgent *agent, bool enabled) {
  Session *s = agent->dead ? NULL : agent->shared;
  if (!s) return;
  /* the breakpoints stay: the frontend that set them is not told */
  s->debugger_enabled = enabled;
  update_armed(agent);
  watch_exceptions(agent);
}

char *qjs_cdp_capture_stack_trace(QJSCDPAgent *agent, int frames_to_skip) {
  if (agent->ncontexts == 0) return NULL;
  JSContext *ctx = agent->contexts[0]->ctx;
  Json *t = json_object();
  json_set(t, "callFrames", capture_frames(agent, ctx, frames_to_skip, 200));
  if (agent->async_depth)
    json_set(t, "parent", stored_trace(agent, running_stack(agent), agent->async_depth));
  char *out = json_print(t, NULL);
  json_free(t);
  return out;
}

void qjs_cdp_set_execution_context(QJSCDPAgent *agent, int id) {
  if (agent->ncontexts != 0) agent->contexts[0]->id = id;
}

void qjs_cdp_pause(QJSCDPAgent *agent) {
  js_mutex_lock(&agent->lock);
  agent->pause_pending = true;
  js_mutex_unlock(&agent->lock);
}

void qjs_cdp_set_wait_hook(
    QJSCDPAgent *agent, QJSCDPWaitFunc *wait, void *opaque) {
  agent->wait = wait;
  agent->wait_opaque = opaque;
}
