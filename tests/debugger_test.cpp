/*
 * Copyright (c) Ammar Ahmed.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 *
 * Tests the engine-level debugger interface: JS_SetDebugTraceHandler,
 * JS_SetDebugExceptionHandler, JS_GetStackDepth, JS_GetLocalVariablesAtLevel,
 * JS_SetVariableAtLevel, JS_EvalInStackFrame, JS_GetFrameInfoAtLevel and
 * JS_SetDebugTraceArmed, in each VM and together with the JIT.
 *
 * These are C entry points on the engine rather than JSI surface, so the tests
 * drive JSRuntime/JSContext directly. What is being protected here:
 *
 *   - The parse-time instrumentation contract. Statement traps exist only in
 *     code parsed while a handler was installed; this is the property that
 *     makes the feature free when unused, and it is easy to break by moving the
 *     emission out of emit_debug().
 *   - `debugger;` firing regardless of when the handler was installed, which is
 *     the only trap that survives ahead-of-time compilation and therefore the
 *     only one that can fire in a precompiled React Native bundle.
 *   - Frame inspection reading through to the real frame, and
 *     JS_SetVariableAtLevel writing through to it -- a copy would silently make
 *     the eventual "set variable value" DevTools command a no-op.
 *   - The abort path leaving a real exception on the context.
 *
 * The engine can be built with JS_ENABLE_DEBUGGER=0
 * (cmake -DQUICKJS_ENABLE_DEBUGGER=OFF), which compiles the whole family out.
 * quickjs.h still declares the functions in that configuration, so calling one
 * fails at LINK time rather than at runtime -- a runtime probe cannot detect
 * it, and a suite that tried would not build. Everything that touches the API
 * is therefore behind a compile-time guard, leaving only the one case that must
 * hold in every configuration: `debugger;` being semantically inert.
 */

#include "small-test.h"

extern "C" {
#include <quickjs.h>
}

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace {

#if JS_ENABLE_DEBUGGER

struct TraceRecord {
  int line = 0;
  int col = 0;
  int flags = 0;
  std::string funcname;
  std::string filename;
  int depth = 0;
};

struct TraceState {
  int calls = 0;
  int debuggerStmts = 0;
  std::vector<TraceRecord> records;
  // Stop and inspect on the Nth call (1-based); 0 = never.
  int inspectAt = 0;
  // Stop and inspect on the `debugger;` trap instead of a call index. Prefer
  // this: a call index is fragile because the *call site* is itself parsed with
  // the handler installed and therefore traps first, so "call 1" is the global
  // frame rather than the function under test. That mistake made an earlier
  // version of this test report zero locals and look like an engine bug.
  bool inspectOnDebuggerStmt = false;
  // Abort (return -1) on the Nth call (1-based); 0 = never.
  int abortAt = 0;
  // Filled in when inspectAt fires.
  std::vector<std::string> locals;
  std::string evalResult;
  int setVarResult = -99;
  // When set, JS_SetVariableAtLevel is called with this name/value at inspect.
  const char *setVarName = nullptr;
  int32_t setVarValue = 0;
};

std::string atomToString(JSContext *ctx, JSAtom a) {
  const char *s = JS_AtomToCString(ctx, a);
  std::string out = s ? s : "";
  if (s) {
    JS_FreeCString(ctx, s);
  }
  return out;
}

int traceCb(
    JSContext *ctx, JSAtom filename, JSAtom funcname, int line, int col,
    int flags, void *opaque) {
  auto *st = static_cast<TraceState *>(opaque);
  st->calls++;
  if (flags & JS_DEBUG_TRACE_DEBUGGER_STMT) {
    st->debuggerStmts++;
  }

  TraceRecord rec;
  rec.line = line;
  rec.col = col;
  rec.flags = flags;
  rec.funcname = atomToString(ctx, funcname);
  rec.filename = atomToString(ctx, filename);
  rec.depth = JS_GetStackDepth(ctx);
  st->records.push_back(rec);

  const bool inspectNow =
      (st->inspectAt != 0 && st->calls == st->inspectAt) ||
      (st->inspectOnDebuggerStmt && (flags & JS_DEBUG_TRACE_DEBUGGER_STMT));
  if (inspectNow) {
    JSDebugLocalVar *vars = nullptr;
    int count = 0;
    if (JS_GetLocalVariablesAtLevel(ctx, 0, &vars, &count) == 0) {
      for (int i = 0; i < count; i++) {
        const char *v = JS_ToCString(ctx, vars[i].value);
        std::string entry = std::string(vars[i].name) + "=" + (v ? v : "?");
        if (vars[i].is_arg) {
          entry += ":arg";
        }
        if (vars[i].is_closure) {
          entry += ":closure";
        }
        st->locals.push_back(entry);
        if (v) {
          JS_FreeCString(ctx, v);
        }
      }
      JS_FreeLocalVariables(ctx, vars, count);
    }

    JSValue r = JS_EvalInStackFrame(ctx, 0, "a + b", 5, "<dbg>");
    if (JS_IsException(r)) {
      JSValue exc = JS_GetException(ctx);
      st->evalResult = "EXCEPTION";
      JS_FreeValue(ctx, exc);
    } else {
      const char *s = JS_ToCString(ctx, r);
      st->evalResult = s ? s : "";
      if (s) {
        JS_FreeCString(ctx, s);
      }
    }
    JS_FreeValue(ctx, r);

    if (st->setVarName != nullptr) {
      st->setVarResult = JS_SetVariableAtLevel(
          ctx, 0, st->setVarName, JS_NewInt32(ctx, st->setVarValue));
    }
  }

  if (st->abortAt != 0 && st->calls >= st->abortAt) {
    return -1;
  }
  return 0;
}

#endif  // JS_ENABLE_DEBUGGER

class DebuggerTest : public ::testing::Test {
 protected:
  void SetUp() override {
    rt_ = JS_NewRuntime();
    ctx_ = JS_NewContext(rt_);
  }
  void TearDown() override {
    JS_FreeContext(ctx_);
    JS_FreeRuntime(rt_);
  }

  JSValue eval(const char *src, const char *name = "<test>") {
    return JS_Eval(ctx_, src, strlen(src), name, JS_EVAL_TYPE_GLOBAL);
  }

  std::string evalToString(const char *src) {
    JSValue v = eval(src);
    if (JS_IsException(v)) {
      JSValue exc = JS_GetException(ctx_);
      JS_FreeValue(ctx_, exc);
      JS_FreeValue(ctx_, v);
      return "EXCEPTION";
    }
    const char *s = JS_ToCString(ctx_, v);
    std::string out = s ? s : "";
    if (s) {
      JS_FreeCString(ctx_, s);
    }
    JS_FreeValue(ctx_, v);
    return out;
  }

  JSRuntime *rt_ = nullptr;
  JSContext *ctx_ = nullptr;
};

// A `debugger;` statement is inert without a handler, in every configuration.
// This is the one test that must pass even when the debugger is compiled out,
// so it deliberately does not skip.
TEST_F(DebuggerTest, DebuggerStatementIsInertWithoutHandler) {
  EXPECT_EQ(
      evalToString("function f(a){ debugger; return a + 1; } f(41)"), "42");
  EXPECT_EQ(
      evalToString(
          "var n = 0; for (var i = 0; i < 3; i++) { debugger; n += i; } n"),
      "3");
  EXPECT_EQ(
      evalToString("(function(){ return 'x'; debugger; return 'y'; })()"), "x");
}

#if JS_ENABLE_DEBUGGER

TEST_F(DebuggerTest, NoTrapsWithoutHandler) {
  TraceState st;
  // Handler installed only *after* the code is parsed and run.
  JSValue v = eval("var q = 1; q + 1");
  JS_FreeValue(ctx_, v);
  EXPECT_EQ(st.calls, 0);
}

// The parse-time contract: code compiled before the handler was installed
// carries no statement traps, and is therefore not steppable.
TEST_F(DebuggerTest, StatementTrapsOnlyInCodeParsedWithHandlerInstalled) {
  JSValue pre = eval("function before(a) { var x = a + 1; return x; }");
  JS_FreeValue(ctx_, pre);

  TraceState st;
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);
  JSValue v = eval("before(1)");
  JS_FreeValue(ctx_, v);
  // The call site itself was parsed with the handler installed, so it traps;
  // the body of before() was not, so it does not. Assert on the function names
  // seen rather than a raw count.
  for (const auto &r : st.records) {
    EXPECT_NE(r.funcname, "before")
        << "body parsed before the handler was installed must not trap";
  }

  st = TraceState{};
  JSValue after =
      eval("function afterFn(a) { var x = a + 1; return x; } afterFn(1)");
  JS_FreeValue(ctx_, after);
  bool sawBody = false;
  for (const auto &r : st.records) {
    if (r.funcname == "afterFn") {
      sawBody = true;
    }
  }
  EXPECT_TRUE(sawBody) << "body parsed with the handler installed must trap";
}

// `debugger;` fires even though the handler was installed after parse: the
// opcode is emitted unconditionally so it survives AOT compilation.
TEST_F(DebuggerTest, DebuggerStatementTrapsEvenWhenParsedWithoutHandler) {
  JSValue pre = eval("function trap(a) { debugger; return a + 1; }");
  JS_FreeValue(ctx_, pre);

  TraceState st;
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);
  EXPECT_EQ(evalToString("trap(41)"), "42");
  EXPECT_EQ(st.debuggerStmts, 1);

  bool found = false;
  for (const auto &r : st.records) {
    if (r.flags & JS_DEBUG_TRACE_DEBUGGER_STMT) {
      EXPECT_EQ(r.funcname, "trap");
      EXPECT_EQ(r.line, 1);
      EXPECT_GE(r.depth, 1);
      found = true;
    }
  }
  EXPECT_TRUE(found);
}

TEST_F(DebuggerTest, FilenameAndLineAreReported) {
  TraceState st;
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);
  const char *src = "function g() {\n  debugger;\n  return 1;\n}\ng();\n";
  JSValue v =
      JS_Eval(ctx_, src, strlen(src), "mysource.js", JS_EVAL_TYPE_GLOBAL);
  JS_FreeValue(ctx_, v);

  bool found = false;
  for (const auto &r : st.records) {
    if (r.flags & JS_DEBUG_TRACE_DEBUGGER_STMT) {
      EXPECT_EQ(r.filename, "mysource.js");
      EXPECT_EQ(r.line, 2);
      found = true;
    }
  }
  EXPECT_TRUE(found);
}

// Arguments, locals and closure captures are all visible, and
// JS_SetVariableAtLevel writes through to the live frame rather than to a copy.
TEST_F(DebuggerTest, InspectAndMutateFrame) {
  TraceState st;
  st.inspectOnDebuggerStmt = true;
  st.setVarName = "c";
  st.setVarValue = 100;
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);

  JSValue pre = eval(
      "function outer() {\n"
      "  var captured = 5;\n"
      "  return function inner(a, b) {\n"
      "    var c = a + b;\n"
      "    debugger;\n"
      "    return c + captured;\n"
      "  };\n"
      "}\n"
      "var fn = outer();\n");
  JS_FreeValue(ctx_, pre);

  st.calls = 0;
  std::string result = evalToString("fn(1, 2)");

  // Guard against the failure mode where nothing traps and every EXPECT below
  // vacuously reports "not reported": assert the trap fired first.
  ASSERT_EQ(st.debuggerStmts, 1) << "the `debugger;` trap did not fire at all";
  ASSERT_FALSE(st.locals.empty()) << "no locals captured; inspection never ran";

  bool sawArgA = false, sawArgB = false, sawLocalC = false, sawClosure = false;
  for (const auto &l : st.locals) {
    if (l == "a=1:arg") sawArgA = true;
    if (l == "b=2:arg") sawArgB = true;
    if (l == "c=3") sawLocalC = true;
    if (l == "captured=5:closure") sawClosure = true;
  }
  EXPECT_TRUE(sawArgA) << "argument a not reported";
  EXPECT_TRUE(sawArgB) << "argument b not reported";
  EXPECT_TRUE(sawLocalC) << "local c not reported with its live value";
  EXPECT_TRUE(sawClosure) << "closure capture not reported";

  EXPECT_EQ(st.evalResult, "3")
      << "JS_EvalInStackFrame must resolve frame args";
  EXPECT_EQ(st.setVarResult, 0) << "JS_SetVariableAtLevel must find local c";
  // c was 3, set to 100, plus the captured 5.
  EXPECT_EQ(result, "105") << "the write must reach the live frame, not a copy";
}

TEST_F(DebuggerTest, SetVariableReportsConstAndMissing) {
  TraceState st;
  st.inspectOnDebuggerStmt = true;
  st.setVarName = "nosuchvariable";
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);
  JSValue pre = eval("function h(a, b) { debugger; return a + b; }");
  JS_FreeValue(ctx_, pre);
  st.calls = 0;
  JSValue v = eval("h(1,2)");
  JS_FreeValue(ctx_, v);
  EXPECT_EQ(st.setVarResult, -1) << "unknown name must report not-found";
}

// Returning non-zero aborts execution with a real exception on the context.
TEST_F(DebuggerTest, HandlerCanAbortExecution) {
  TraceState st;
  st.abortAt = 1;
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);

  JSValue pre = eval("function k() { debugger; return 'ran'; }");
  JS_FreeValue(ctx_, pre);
  st.calls = 0;

  JSValue v = eval("k()");
  ASSERT_TRUE(JS_IsException(v));
  JS_FreeValue(ctx_, v);
  JSValue exc = JS_GetException(ctx_);
  EXPECT_FALSE(JS_IsUninitialized(exc))
      << "abort must leave a real exception, not JS_UNINITIALIZED";
  const char *s = JS_ToCString(ctx_, exc);
  EXPECT_NE(std::string(s ? s : ""), "");
  if (s) {
    JS_FreeCString(ctx_, s);
  }
  JS_FreeValue(ctx_, exc);
}

// Clearing the handler stops the traps and leaves behaviour unchanged.
TEST_F(DebuggerTest, ClearingHandlerStopsTraps) {
  TraceState st;
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);
  JSValue pre = eval("function m() { debugger; return 3; }");
  JS_FreeValue(ctx_, pre);
  st.calls = 0;
  EXPECT_EQ(evalToString("m()"), "3");
  EXPECT_GT(st.calls, 0);

  JS_SetDebugTraceHandler(ctx_, nullptr, nullptr);
  st.calls = 0;
  EXPECT_EQ(evalToString("m()"), "3");
  EXPECT_EQ(st.calls, 0);
}

// Compiled code is thrown away when a debugger comes: `debugger` stops in a
// function that was hot before, also in one that was built into its caller.
TEST_F(DebuggerTest, DebuggerStatementStopsInFunctionsThatWereCompiled) {
  JSValue pre = eval(
      "function deep(a) { debugger; return a + 1; }\n"
      "function caller(n) { var s = 0; for (var i = 0; i < n; i++) s = deep(s); return s; }\n"
      "for (var k = 0; k < 300; k++) caller(1000); caller(1000)");
  JS_FreeValue(ctx_, pre);
  TraceState st;
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);
  EXPECT_EQ(evalToString("caller(3)"), "3");
  EXPECT_EQ(st.debuggerStmts, 3);
  JS_SetDebugTraceHandler(ctx_, nullptr, nullptr);
}

struct Probe {
  int calls = 0;
  int writeAt = 0;  // the call at which `name` is set to 100 in the caller
  int level = 1;
  const char *name = "a";
  int result = -99;
  std::string seen, after;
};

static std::string variableOf(JSContext *ctx, int level, const char *name) {
  JSDebugLocalVar *vars = nullptr;
  int count = 0;
  std::string out = "none";
  if (JS_GetLocalVariablesAtLevel(ctx, level, &vars, &count) < 0) return "bad";
  for (int i = 0; i < count; i++)
    if (strcmp(vars[i].name, name) == 0) {
      const char *s = JS_ToCString(ctx, vars[i].value);
      out = s ? s : "?";
      JS_FreeCString(ctx, s);
    }
  JS_FreeLocalVariables(ctx, vars, count);
  return out;
}

static JSValue probeCall(JSContext *ctx, JSValue, int, JSValue *) {
  auto *p = static_cast<Probe *>(JS_GetContextOpaque(ctx));
  if (++p->calls == p->writeAt) {
    p->seen = variableOf(ctx, p->level, p->name);
    p->result = JS_SetVariableAtLevel(
        ctx, p->level, p->name, JS_NewInt32(ctx, 100));
    p->after = variableOf(ctx, p->level, p->name);
  }
  return JS_NewInt32(ctx, 0);
}

// A variable of a function that runs in compiled code is written, and the
// function goes on with it: an argument, one that is assigned to, one of a
// function built into its caller, and one that a closure captures.
TEST_F(DebuggerTest, VariablesOfCompiledFunctionsCanBeSet) {
  struct Case {
    const char *source, *call, *name, *seen, *want;
    int level;
  } cases[] = {
      {"function f(a) { probe(); return a * 2; }", "f(7)", "a", "7", "200", 1},
      {"function f(a) { a = a + 1; probe(); return a * 2; }", "f(7)", "a", "8", "200", 1},
      {"function g(a) { return probe() + a * 2; }\n"
       "function f(b) { return g(b) + b; }", "f(7)", "a", "7", "207", 1},
      {"function g(x) { return probe() + x; }\n"
       "function f(a) { return g(1) + a; }", "f(7)", "a", "7", "101", 2},
      {"function f(b) { var a = b; var h = () => a; probe(); return h() + a; }",
       "f(7)", "a", "7", "200", 1},
      {"function f(b) { let a = b; try { probe(); } catch (e) { return -1 } return a * 2; }",
       "f(7)", "a", "7", "200", 1},
      {"function f(a) { var s = 0; for (var i = 0; i < 1; i++) { probe(); s += a; } return s; }",
       "f(7)", "a", "7", "100", 1},
  };
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(
      ctx_, global, "probe", JS_NewCFunction(ctx_, probeCall, "probe", 0));
  JS_FreeValue(ctx_, global);
  auto onThrow = [](JSContext *, JSValueConst, int, void *) {};
  for (const Case &c : cases) {
    Probe p;
    p.name = c.name;
    p.level = c.level;
    JS_SetContextOpaque(ctx_, &p);
    JS_FreeValue(ctx_, eval(c.source));
    JS_SetDebugExceptionHandler(ctx_, onThrow, nullptr);
    const std::string warm = std::string("for (var k = 0; k < 60000; k++) ") + c.call;
    const std::string before = evalToString(warm.c_str());
    for (int again = 0; again < 3; again++) {
      p.writeAt = p.calls + 1;
      EXPECT_EQ(evalToString(c.call), c.want) << c.source;
      EXPECT_EQ(p.result, 0) << c.source;
      EXPECT_EQ(p.seen, c.seen) << c.source;
      EXPECT_EQ(p.after, "100") << c.source;
      p.writeAt = 0;
      EXPECT_EQ(evalToString(warm.c_str()), before) << c.source;
    }
    JS_SetDebugExceptionHandler(ctx_, nullptr, nullptr);
  }
  JS_SetContextOpaque(ctx_, nullptr);
}

// Arming is a SEPARATE switch from handler installation, and it has to work in
// both directions. The disarm direction is the optimization and gets exercised
// by everything; the ARM direction is the one that silently breaks a debugger,
// because a `Debugger.setBreakpointsActive(true)` that fails to re-arm loses
// every subsequent breakpoint while reporting success. The same body is run
// three times so the assertion is about the switch and not about which code is
// being executed.
TEST_F(DebuggerTest, DisarmingStopsTrapsAndRearmingRestoresThem) {
  TraceState st;
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);
  JSValue pre =
      eval("function body(a) { var x = a + 1; var y = x + 1; return y; }");
  JS_FreeValue(ctx_, pre);

  // Installing a handler ARMS it, so the first run traps with no explicit
  // JS_SetDebugTraceArmed call at all.
  st = TraceState{};
  EXPECT_EQ(evalToString("body(1)"), "3");
  const int armedCalls = st.calls;
  EXPECT_GT(armedCalls, 0) << "a freshly installed handler must be armed";

  JS_SetDebugTraceArmed(ctx_, false);
  st = TraceState{};
  EXPECT_EQ(evalToString("body(1)"), "3");
  EXPECT_EQ(st.calls, 0) << "disarmed: the trap must not reach the handler";

  // The inversion. This is the assertion the suite was missing.
  JS_SetDebugTraceArmed(ctx_, true);
  st = TraceState{};
  EXPECT_EQ(evalToString("body(1)"), "3");
  EXPECT_GT(st.calls, 0) << "re-arming must restore traps";
}

// `debugger;` is exempt from arming: an attached-but-idle session still has to
// stop on an explicit keyword. Its traps exist only where the programmer wrote
// one, so delivering them unconditionally costs nothing.
TEST_F(DebuggerTest, DebuggerStatementStillTrapsWhileDisarmed) {
  TraceState st;
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);
  JSValue pre = eval(
      "function withKeyword() { debugger; return 7; }"
      "function without() { var z = 7; return z; }");
  JS_FreeValue(ctx_, pre);

  JS_SetDebugTraceArmed(ctx_, false);

  st = TraceState{};
  EXPECT_EQ(evalToString("without()"), "7");
  EXPECT_EQ(st.calls, 0)
      << "ordinary statements must stay silent when disarmed";

  st = TraceState{};
  EXPECT_EQ(evalToString("withKeyword()"), "7");
  EXPECT_GT(st.calls, 0) << "`debugger;` must fire even when disarmed";
}

TEST_F(DebuggerTest, StackDepthGrowsWithNesting) {
  TraceState st;
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);
  JSValue pre = eval(
      "function lvl3() { debugger; return 1; }\n"
      "function lvl2() { return lvl3(); }\n"
      "function lvl1() { return lvl2(); }\n");
  JS_FreeValue(ctx_, pre);
  st.calls = 0;

  JSValue shallow = eval("lvl3()");
  JS_FreeValue(ctx_, shallow);
  ASSERT_FALSE(st.records.empty());
  int shallowDepth = 0;
  for (const auto &rec : st.records)
    shallowDepth = std::max(shallowDepth, rec.depth);

  st.records.clear();
  JSValue deep = eval("lvl1()");
  JS_FreeValue(ctx_, deep);
  ASSERT_FALSE(st.records.empty());
  int deepDepth = 0;
  for (const auto &rec : st.records) deepDepth = std::max(deepDepth, rec.depth);

  EXPECT_GT(deepDepth, shallowDepth);
}

// No frame at the requested level must be reported, not crash.
TEST_F(DebuggerTest, OutOfRangeLevelIsSafe) {
  JSDebugLocalVar *vars = reinterpret_cast<JSDebugLocalVar *>(0x1);
  int count = -1;
  EXPECT_EQ(JS_GetLocalVariablesAtLevel(ctx_, 9999, &vars, &count), 0);
  EXPECT_EQ(vars, nullptr);
  EXPECT_EQ(count, 0);
  JS_FreeLocalVariables(ctx_, nullptr, 0);

  EXPECT_EQ(JS_SetVariableAtLevel(ctx_, 9999, "x", JS_NewInt32(ctx_, 1)), -1);

  JSValue v = JS_EvalInStackFrame(ctx_, 9999, "1", 1, "<dbg>");
  EXPECT_TRUE(JS_IsException(v));
  JS_FreeValue(ctx_, v);
  JSValue exc = JS_GetException(ctx_);
  JS_FreeValue(ctx_, exc);

  JSDebugFrameInfo info;
  std::memset(&info, 0xAA, sizeof(info));
  EXPECT_EQ(JS_GetFrameInfoAtLevel(ctx_, 9999, &info), -1);
  EXPECT_EQ(info.filename, JS_ATOM_NULL);
  EXPECT_EQ(info.line, -1);
  EXPECT_EQ(JS_GetFrameInfoAtLevel(ctx_, 0, nullptr), -1);
}

/*
 * Every frame on the stack, not just the trapping one, must report its own
 * script, function name, line and column. Without that a Chrome DevTools
 * `Debugger.paused` event has no call frames and the debugger shows no stack.
 *
 * The assertion that matters is the one on level 0. quickjs keeps the program
 * counter in a JS_CallInternal local and only writes it into the frame at
 * points that can re-enter the engine, so the innermost frame -- the one the
 * user is looking at -- is the one that reports a stale line if that write is
 * ever removed, while every outer frame stays correct. A test that checked only
 * the outer frames would pass against a broken engine.
 */
TEST_F(DebuggerTest, FrameInfoAtEveryLevel) {
  struct Captured {
    std::vector<std::string> funcs;
    std::vector<int> lines;
    std::vector<std::string> files;
    int depth = 0;
    int traps = 0;
  };
  static Captured cap;
  cap = Captured{};

  auto cb = [](JSContext *ctx, JSAtom, JSAtom, int, int, int flags,
               void *) -> int {
    if (!(flags & JS_DEBUG_TRACE_DEBUGGER_STMT)) {
      return 0;
    }
    cap.traps++;
    cap.depth = JS_GetStackDepth(ctx);
    for (int level = 0; level < cap.depth; ++level) {
      JSDebugFrameInfo info;
      if (JS_GetFrameInfoAtLevel(ctx, level, &info) != 0) {
        break;
      }
      const char *fn = info.func_name == JS_ATOM_NULL
                           ? nullptr
                           : JS_AtomToCString(ctx, info.func_name);
      cap.funcs.emplace_back(fn ? fn : "");
      if (fn) {
        JS_FreeCString(ctx, fn);
      }
      const char *file = info.filename == JS_ATOM_NULL
                             ? nullptr
                             : JS_AtomToCString(ctx, info.filename);
      cap.files.emplace_back(file ? file : "");
      if (file) {
        JS_FreeCString(ctx, file);
      }
      cap.lines.push_back(info.line);
    }
    return 0;
  };

  JS_SetDebugTraceHandler(ctx_, cb, nullptr);
  // Line 1 is `function inner`, so the `debugger;` is on line 2 and the calls
  // that got us there are on lines 5 and 8.
  JSValue v = eval(
      "function inner() {\n"
      "  debugger;\n"
      "  return 1;\n"
      "}\n"
      "function middle() {\n"
      "  return inner();\n"
      "}\n"
      "function outer() {\n"
      "  return middle();\n"
      "}\n"
      "outer();\n");
  JS_FreeValue(ctx_, v);

  ASSERT_EQ(cap.traps, 1) << "the debugger; trap never fired -- the rest of "
                             "this test would pass vacuously";
  ASSERT_GE(cap.funcs.size(), 4u) << "expected inner/middle/outer/<eval>";

  EXPECT_EQ(cap.funcs[0], "inner");
  EXPECT_EQ(cap.funcs[1], "middle");
  EXPECT_EQ(cap.funcs[2], "outer");

  // The point of the patch: level 0 has a real line, and it is the line of
  // the `debugger;` statement rather than the line of the outermost call.
  EXPECT_EQ(cap.lines[0], 2);
  EXPECT_EQ(cap.lines[1], 6);
  EXPECT_EQ(cap.lines[2], 9);

  for (const auto &f : cap.files) {
    EXPECT_EQ(f, "<test>");
  }
}

TEST_F(DebuggerTest, OptimizedArgumentsAreMaterializedForFrameInspection) {
  TraceState st;
  st.inspectOnDebuggerStmt = true;
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);

  JSValue v =
      eval("function f(a) { arguments.length; debugger; return a; } f(7)");
  JS_FreeValue(ctx_, v);

  auto it = std::find_if(
      st.locals.begin(), st.locals.end(), [](const std::string &local) {
        return local.rfind("arguments=", 0) == 0;
      });
  ASSERT_NE(it, st.locals.end());
  EXPECT_NE(*it, "arguments=undefined");
}

/*
 * A1: the light register frames must be visible to the debugger entry points.
 *
 * A light frame has no JSStackFrame, so the old walk (current_stack_frame ->
 * prev_frame) skipped it: the depth was short by one per light frame, its
 * function had no name or line, and its arguments were unreachable. The
 * inspection below runs from a native function called by the innermost light
 * frame, which is the shape a debugger bridge has when a breakpoint lands in
 * one.
 *
 * `boot` is the record frame that the first call of the activation produces
 * (the light path needs an arena), and it calls the three light functions, so
 * `inner`/`middle`/`outer` are all light by construction. The expected values
 * are the same in the stack build, where those frames are ordinary
 * JSStackFrames: depth, every level's name and call-site line, and each
 * level's first argument.
 */
TEST_F(DebuggerTest, LightFramesAreVisibleToFrameInspection) {
  struct Level {
    std::string func;
    int line = -1;
    bool is_native = false;
    std::vector<std::string> args;
  };
  struct Captured {
    int depth = 0;
    std::vector<Level> levels;
  };
  static Captured cap;
  cap = Captured{};

  auto probe = [](JSContext *ctx, JSValueConst, int,
                  JSValueConst *) -> JSValue {
    cap.depth = JS_GetStackDepth(ctx);
    for (int level = 0; level < cap.depth; ++level) {
      JSDebugFrameInfo info;
      Level lv;
      if (JS_GetFrameInfoAtLevel(ctx, level, &info) != 0) {
        break;
      }
      lv.is_native = info.is_native;
      if (info.func_name != JS_ATOM_NULL) {
        const char *s = JS_AtomToCString(ctx, info.func_name);
        lv.func = s ? s : "";
        if (s) {
          JS_FreeCString(ctx, s);
        }
      }
      lv.line = info.line;
      JSDebugLocalVar *vars = nullptr;
      int count = 0;
      if (JS_GetLocalVariablesAtLevel(ctx, level, &vars, &count) == 0) {
        for (int i = 0; i < count; ++i) {
          if (!vars[i].is_arg) {
            continue;
          }
          const char *s = JS_ToCString(ctx, vars[i].value);
          lv.args.push_back(std::string(vars[i].name) + "=" + (s ? s : "?"));
          if (s) {
            JS_FreeCString(ctx, s);
          }
        }
        JS_FreeLocalVariables(ctx, vars, count);
      }
      cap.levels.push_back(std::move(lv));
    }
    return JS_UNDEFINED;
  };

  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(
      ctx_, global, "probe", JS_NewCFunction(ctx_, probe, "probe", 0));
  JS_FreeValue(ctx_, global);

  JSValue v = eval(
      "function boot() { return outer(1); }\n"
      "function outer(c) { return middle(c + 1); }\n"
      "function middle(b) { return inner(b + 1); }\n"
      "function inner(a) { return probe(a + 1); }\n"
      "boot();\n");
  JS_FreeValue(ctx_, v);

  // probe + inner + middle + outer + boot + the eval frame. Before the light
  // frames were walked this was 3.
  ASSERT_EQ(cap.depth, 6) << "light frames are missing from the depth";
  ASSERT_EQ(cap.levels.size(), 6u);

  EXPECT_TRUE(cap.levels[0].is_native);

  ASSERT_EQ(cap.levels[1].func, "inner");
  EXPECT_EQ(cap.levels[1].line, 4);
  EXPECT_EQ(cap.levels[1].args, (std::vector<std::string>{"a=3"}));

  ASSERT_EQ(cap.levels[2].func, "middle");
  EXPECT_EQ(cap.levels[2].line, 3);
  EXPECT_EQ(cap.levels[2].args, (std::vector<std::string>{"b=2"}));

  ASSERT_EQ(cap.levels[3].func, "outer");
  EXPECT_EQ(cap.levels[3].line, 2);
  EXPECT_EQ(cap.levels[3].args, (std::vector<std::string>{"c=1"}));

  EXPECT_EQ(cap.levels[4].func, "boot");
  EXPECT_EQ(cap.levels[4].line, 1);
  EXPECT_EQ(cap.levels[5].func, "<eval>");
  EXPECT_EQ(cap.levels[5].line, 5);
}

// A stack that is held reads the same as one that is not, also out of order and
// while other code runs on top of it.
TEST_F(DebuggerTest, AHeldStackHasTheSameFrames) {
  static std::string plain, held, back, inside;
  static int depth;
  static bool nested;
  static auto text = [](JSContext *ctx, int level) {
    JSDebugFrameInfo f;
    if (JS_GetFrameInfoAtLevel(ctx, level, &f) != 0) return std::string("none;");
    const char *name =
        f.func_name == JS_ATOM_NULL ? nullptr : JS_AtomToCString(ctx, f.func_name);
    std::string out = (name ? name : "") + (":" + std::to_string(f.line)) + ":" +
                      std::to_string(f.col) + (JS_CanRestartFrame(ctx, level) ? "r" : "") + ";";
    JS_FreeCString(ctx, name);
    return out;
  };
  static auto all = [](JSContext *ctx) {
    std::string out;
    for (int i = 0; i <= JS_GetStackDepth(ctx); i++) out += text(ctx, i);
    return out;
  };
  plain = held = back = inside = "";
  nested = false;
  auto probe = [](JSContext *ctx, JSValueConst, int, JSValueConst *) -> JSValue {
    if (nested) {
      inside = all(ctx);
      return JS_UNDEFINED;
    }
    depth = JS_GetStackDepth(ctx);
    plain = all(ctx);
    JS_HoldDebugStack(ctx, true);
    held = all(ctx);
    text(ctx, depth / 2);
    nested = true;
    const char code[] = "(function top() { probe() })()";
    JS_FreeValue(ctx, JS_EvalInDebugScope(ctx, 1, 0, code, sizeof(code) - 1, "<in>"));
    for (int i = depth; i >= 0; i--) back = text(ctx, i) + back;
    JS_HoldDebugStack(ctx, false);
    return JS_UNDEFINED;
  };
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(ctx_, global, "probe", JS_NewCFunction(ctx_, probe, "probe", 0));
  JS_FreeValue(ctx_, global);
  // only code that was compiled for a debugger can be restarted
  JS_SetDebugTraceHandler(
      ctx_, [](JSContext *, JSAtom, JSAtom, int, int, int, void *) { return 0; }, nullptr);
  JS_FreeValue(ctx_, eval("function down(n) {\n"
                          "  if (n === 0) return probe(), 0;\n"
                          "  if (n % 7 === 0) return [n].map(x => down(x - 1))[0] + 1;\n"
                          "  if (n === 30) { gen().next(); return 1; }\n"
                          "  return down(n - 1) + 1;\n"
                          "}\n"
                          "function* gen() { yield down(29); }\n"
                          "down(60);\n"));
  EXPECT_GT(depth, 60);
  EXPECT_EQ(held, plain);
  EXPECT_EQ(back, plain);
  EXPECT_NE(inside.find("top:"), std::string::npos) << inside;
  EXPECT_NE(plain.find("r;"), std::string::npos) << plain;
}

// --- the pause on exceptions ------------------------------------------------

struct Thrown {
  std::string seen;     // "value uncaught" or "value caught", joined by ", "
  const char *expr = nullptr;  // evaluated in the innermost frame each time
  std::string answer;
  int count = 0, uncaught = 0;
};

std::string valueToString(JSContext *ctx, JSValueConst v) {
  const char *s = JS_ToCString(ctx, v);
  std::string out = s ? s : "?";
  if (s)
    JS_FreeCString(ctx, s);
  else
    JS_FreeValue(ctx, JS_GetException(ctx));
  return out;
}

void onException(
    JSContext *ctx, JSValueConst exc, int how, void *opaque) {
  const bool uncaught = (how & JS_DEBUG_UNCAUGHT) != 0;
  auto *t = static_cast<Thrown *>(opaque);
  t->count++;
  t->uncaught += uncaught;
  if (t->seen.size() < 200) {
    if (!t->seen.empty()) t->seen += ", ";
    t->seen += valueToString(ctx, exc) + (uncaught ? " uncaught" : " caught");
  }
  if (t->expr) {
    JSValue v =
        JS_EvalInStackFrame(ctx, 0, t->expr, strlen(t->expr), "<expr>");
    if (JS_IsException(v)) {
      JS_FreeValue(ctx, JS_GetException(ctx));
      t->answer = "EXCEPTION";
    } else {
      t->answer = valueToString(ctx, v);
    }
    JS_FreeValue(ctx, v);
  }
}

struct ThrowCase {
  const char *source;
  const char *expected;
};

const ThrowCase kThrows[] = {
    {"throw 1", "1 uncaught"},
    {"try { throw 1 } catch (e) {}", "1 caught"},
#if QJS_EMBED
    {"null.x",
     "TypeError: Cannot read properties of null (reading 'x') uncaught"},
#else
    {"null.x", "TypeError: cannot read property 'x' of null uncaught"},
#endif
    {"try { try { throw 2 } finally { 1 } } catch (e) {}", "2 caught"},
    {"try { try { throw 2 } finally { } } catch { }", "2 caught"},
    {"try { throw 'x' } finally { 1 }", "x uncaught"},
    {"var n = 0; try { throw 'x' } finally { n++ }", "x uncaught"},
    // the catch has gone when its body throws
    {"try { throw 4 } catch (e) { throw e }", "4 caught, 4 uncaught"},
    {"try { throw 4 } catch (e) { throw 5 } finally { 1 }",
     "4 caught, 5 uncaught"},
    {"function f() { throw 6 } function g() { f() } try { g() } catch (e) {}",
     "6 caught"},
    {"function f() { throw 6 } function g() { f() } g()", "6 uncaught"},
    // through native code
    {"[1].forEach(function () { throw 7 })", "7 uncaught"},
    {"try { [1].forEach(function () { throw 7 }) } catch (e) {}", "7 caught"},
    {"for (var x of [1, 2]) throw 8", "8 uncaught"},
    {"try { for (var x of [1, 2]) { throw 8 } } catch (e) {}", "8 caught"},
    {"function* g() { try { yield 1; throw 9 } finally { 1 } }"
     " for (var x of g()) ;",
     "9 uncaught"},
    {"function* g() { yield 1; throw 9 }"
     " try { for (var x of g()) ; } catch (e) {}",
     "9 caught"},
    // into a promise, and out of it into another function that catches: once
    {"(async function () { throw 10 })()", "10 uncaught"},
    {"async function f() { await 0; throw 11 }"
     " (async function () { try { await f() } catch (e) {} })()",
     "11 caught"},
    {"(async function () { await 0; try { throw 12 } catch (e) {} })()",
     "12 caught"},
    {"1 + 1", ""}};

TEST_F(DebuggerTest, EachExceptionIsReportedOnce) {
  for (int parsedWithTraps = 0; parsedWithTraps < 2; parsedWithTraps++) {
    for (const ThrowCase &c : kThrows) {
      Thrown t;
      TraceState st;
      if (parsedWithTraps) JS_SetDebugTraceHandler(ctx_, traceCb, &st);
      JS_SetDebugExceptionHandler(ctx_, onException, &t);
      JSValue v = eval(c.source);
      if (JS_IsException(v)) JS_FreeValue(ctx_, JS_GetException(ctx_));
      JS_FreeValue(ctx_, v);
      JSContext *job;
      while (JS_ExecutePendingJob(rt_, &job) > 0) {
      }
      JS_SetDebugExceptionHandler(ctx_, nullptr, nullptr);
      JS_SetDebugTraceHandler(ctx_, nullptr, nullptr);
      EXPECT_EQ(t.seen, std::string(c.expected)) << c.source;
    }
  }
}

TEST_F(DebuggerTest, NothingCatchesWhatAModuleThrowsAfterAnAwait) {
  Thrown t;
  JS_SetDebugExceptionHandler(ctx_, onException, &t);
  const std::string source = "await 1; throw 'late'";
  JSValue v = JS_Eval(
      ctx_, source.c_str(), source.size(), "late.js", JS_EVAL_TYPE_MODULE);
  JSContext *job;
  while (JS_ExecutePendingJob(rt_, &job) > 0) {
  }
  JS_SetDebugExceptionHandler(ctx_, nullptr, nullptr);
  JS_FreeValue(ctx_, v);
  EXPECT_EQ(t.seen.rfind("late uncaught", 0), 0u) << t.seen;
}

// The functions become hot, so that the JIT, if there is one, compiles both
// the one that throws and the one that catches.
TEST_F(DebuggerTest, ExceptionsOfHotCode) {
  Thrown t;
  t.expr = "a";
  JS_SetDebugExceptionHandler(ctx_, onException, &t);
  EXPECT_EQ(
      evalToString(
          "function thrower(a) { if (a % 100 == 99) throw a; return a }\n"
          "function through(a) { return thrower(a) + 1 }\n"
          "function catcher(n) { var c = 0; for (var i = 0; i < n; i++) {\n"
          "  try { through(i) } catch (e) { c += e } } return c }\n"
          "catcher(200000)"),
      "200098000");
  EXPECT_EQ(t.count, 2000);
  EXPECT_EQ(t.uncaught, 0);
  EXPECT_EQ(t.seen.rfind("99 caught, 199 caught", 0), 0u);
  // compiled code no longer keeps an argument that nothing reads after the throw
  EXPECT_TRUE(t.answer == "199999" || t.answer == "undefined") << t.answer;
  // a `finally` around it is no catch, in hot code either
  t = Thrown();
  EXPECT_EQ(
      evalToString(
          "function cleans(n) { var c = 0; for (var i = 0; i < n; i++) {\n"
          "  try { c += through(i % 99) } finally { c++ } }\n"
          "  try { through(99) } finally { c++ } return c }\n"
          "cleans(100000)"),
      "EXCEPTION");
  EXPECT_EQ(t.seen, "99 uncaught");
  t = Thrown();
  EXPECT_EQ(evalToString("through(5); through(299)"), "EXCEPTION");
  EXPECT_EQ(t.seen, "299 uncaught");
}

TEST_F(DebuggerTest, TheProgramGoesOnWithItsOwnException) {
  Thrown t;
  t.expr = "nothing.here";
  JS_SetDebugExceptionHandler(ctx_, onException, &t);
  EXPECT_EQ(
      evalToString(
          "var r; function f(a) { throw new Error('mine ' + a) }"
          "try { f(3) } catch (e) { r = e.message + (e.stack.length > 0) } r"),
      "mine 3true");
  EXPECT_EQ(t.answer, "EXCEPTION");
}

// --- together with compiled code --------------------------------------------

struct StackSeen {
  int calls = 0, wrong = 0;
  std::string first, differs;
};

std::string describeStack(JSContext *ctx) {
  std::string out;
  JSDebugFrameInfo info;
  for (int level = 0; JS_GetFrameInfoAtLevel(ctx, level, &info) == 0;
       level++) {
    if (info.is_native) {
      out += "native;";
      continue;
    }
    out += atomToString(ctx, info.func_name) + ":" + std::to_string(info.line);
    out += ";";
  }
  return out;
}

StackSeen stackSeen;

// The stack is the same each time, and an argument that is known is right.
JSValue checkStack(JSContext *ctx, JSValueConst, int, JSValueConst *argv) {
  StackSeen &s = stackSeen;
  const std::string now = describeStack(ctx);
  if (s.calls++ == 0) s.first = now;
  if (now != s.first) {
    s.wrong++;
    s.differs = now;
  }
  const std::string wanted = valueToString(ctx, argv[0]);
  for (int level = 1; level <= 2; level++) {
    JSDebugLocalVar *vars = nullptr;
    int count = 0;
    JS_GetLocalVariablesAtLevel(ctx, level, &vars, &count);
    bool found = false;
    for (int i = 0; i < count; i++) {
      if (strcmp(vars[i].name, "a") != 0) continue;
      const std::string v = valueToString(ctx, vars[i].value);
      found = v == wanted || v == "undefined";
      if (!found) s.differs = "a=" + v + " and not " + wanted;
    }
    if (!found) s.wrong++;
    JS_FreeLocalVariables(ctx, vars, count);
  }
  return JS_DupValue(ctx, argv[0]);
}

TEST_F(DebuggerTest, TheStackLooksTheSameInCompiledCode) {
  stackSeen = StackSeen();
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(
      ctx_, global, "check", JS_NewCFunction(ctx_, checkStack, "check", 1));
  JS_FreeValue(ctx_, global);
  EXPECT_EQ(
      evalToString(
          "function inner(a) { var r = check(a);\n return r + 1 }\n"
          "function outer(a) {\n var r = inner(a); return r + 1 }\n"
          "function loop(n) { var s = 0; for (var i = 0; i < n; i++)\n"
          " s += outer(i); return s }\n"
          "loop(60000)"),
      "1800090000");
  EXPECT_EQ(stackSeen.calls, 60000);
  EXPECT_EQ(stackSeen.wrong, 0) << stackSeen.differs << " / "
                                << stackSeen.first;
  EXPECT_EQ(
      stackSeen.first,
      std::string("native;inner:1;outer:4;loop:6;<eval>:7;"));
}

// A loop that is interrupted is where the program is, not the last call before it.
TEST_F(DebuggerTest, AnInterruptedLoopIsThePlace) {
  std::vector<int> lines;
  JS_SetInterruptHandler(
      rt_,
      [](JSContext *ctx, void *opaque) {
        JSDebugFrameInfo f;
        if (JS_GetFrameInfoAtLevel(ctx, 0, &f) == 0)
          static_cast<std::vector<int> *>(opaque)->push_back(f.line);
        return 0;
      },
      &lines);
  EXPECT_EQ(
      evalToString(
          "function g() { return 0; }\n"
          "function f() { var i = g();\n"
          "  while (i < 1000000)\n"
          "    i++;\n"
          "  return i; }\n"
          "f()"),
      "1000000");
  JS_SetInterruptHandler(rt_, nullptr, nullptr);
  EXPECT_FALSE(lines.empty());
  for (int line : lines) EXPECT_TRUE(line == 3 || line == 4) << line;
}

// Code parsed with a handler keeps its stops however hot it is; other code
// that is as hot does not get in the way.
TEST_F(DebuggerTest, HotCodeKeepsItsStops) {
  EXPECT_EQ(
      evalToString(
          "function before(n) { var s = 0; for (var i = 0; i < n; i++) s += i;"
          " return s } before(100000)"),
      "4999950000");
  TraceState st;
  JS_SetDebugTraceHandler(
      ctx_,
      [](JSContext *, JSAtom, JSAtom, int line, int, int flags, void *opaque) {
        if (line == 2 && !(flags & JS_DEBUG_TRACE_RETURN))
          static_cast<TraceState *>(opaque)->calls++;
        return 0;
      },
      &st);
  EXPECT_EQ(
      evalToString(
          "function one(a) {\n"
          "  a = a + 1;\n"
          "  return a;\n"
          "}\n"
          "function loop(n) { var s = 0; for (var i = 0; i < n; i++)"
          " s += one(i) + before(2); return s }\n"
          "loop(100000)"),
      "5000150000");
  EXPECT_EQ(st.calls, 100000);
#if defined(QJS_JIT_DEBUG) && QJS_JIT_DEBUG
  if (JS_GetJITMode(rt_) > 0) {
    JSValue global = JS_GetGlobalObject(ctx_);
    JSValue b = JS_GetPropertyStr(ctx_, global, "before");
    JSValue o = JS_GetPropertyStr(ctx_, global, "one");
    printf(
        "compiled: before %d, one %d\n", JS_JITTestFunction(ctx_, b, 0),
        JS_JITTestFunction(ctx_, o, 0));
    JS_FreeValue(ctx_, b);
    JS_FreeValue(ctx_, o);
    JS_FreeValue(ctx_, global);
  }
#endif
}

TEST_F(DebuggerTest, ADebuggerStatementOfOlderCodeThatGetsHot) {
  JS_FreeValue(ctx_, eval("function f(a) { debugger; return a + 1 }"));
  TraceState st;
  JS_SetDebugTraceHandler(
      ctx_,
      [](JSContext *, JSAtom, JSAtom, int, int, int flags, void *opaque) {
        if (flags & JS_DEBUG_TRACE_DEBUGGER_STMT)
          static_cast<TraceState *>(opaque)->debuggerStmts++;
        return 0;
      },
      &st);
  JS_SetDebugTraceArmed(ctx_, false);
  EXPECT_EQ(
      evalToString("var s = 0; for (var i = 0; i < 50000; i++) s += f(i); s"),
      "1250025000");
  EXPECT_EQ(st.debuggerStmts, 50000);
}

// Evaluating in a frame that is not the innermost one, with collections, and
// with a closure that outlives the evaluation.
JSValue evalAbove(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
  int32_t level = 0;
  JS_ToInt32(ctx, &level, argv[0]);
  const std::string text = valueToString(ctx, argv[1]);
  if (argc > 2) {
    JSValue v = JS_DupValue(ctx, argv[2]);
    return JS_NewInt32(
        ctx, JS_SetVariableAtLevel(ctx, level, text.c_str(), v));
  }
  JSValue r =
      JS_EvalInStackFrame(ctx, level, text.c_str(), text.size(), "<above>");
  JS_RunGC(JS_GetRuntime(ctx));
  return r;
}

TEST_F(DebuggerTest, EvaluatingInAnOuterFrame) {
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(
      ctx_, global, "above", JS_NewCFunction(ctx_, evalAbove, "above", 2));
  JS_FreeValue(ctx_, global);
  EXPECT_EQ(
      evalToString(
          "function inner(p) { var q = { v: p.v * 2 };\n"
          "  var r = above(2, 'x.v + y.length'); return r + q.v + p.v }\n"
          "function outer(x) { var y = ['a', 'b']; var z = { v: 5 };\n"
          "  var i = inner(z); return i + x.v + y.length + z.v }\n"
          "outer({ v: 100 })"),
      "224");
  EXPECT_EQ(
      evalToString(
          "function counts() { var n = 1, get = function () { return n };\n"
          "  above(1, 'globalThis.add = function () { n += 10 }');\n"
          "  add(); add(); return get() + ' ' + n }\n"
          "counts()"),
      "21 21");
  EXPECT_EQ(
      evalToString(
          "function sets(o) { var l = { v: 1 };\n"
          "  var a = above(1, 'o', { v: 7 }), b = above(1, 'l', { v: 8 });\n"
          "  for (var i = 0; i < 1000; i++) ({ i });\n"
          "  return [a, b, o.v, l.v].join() }\n"
          "sets({ v: 0 })"),
      "0,0,7,8");
  // hot, so that the frames are those of compiled code, which may have no such
  // object at all: the value is the right one or undefined, and the program
  // computes the same
  EXPECT_EQ(
      evalToString(
          "var wrong = 0;\n"
          "function callee(a) { var r = above(1, 'a === undefined ? -1 : a.v');\n"
          "  if (r != -1 && r !== a.v) wrong++; return a.v }\n"
          "function hot(n) { var t = 0; for (var i = 0; i < n; i++)\n"
          "  t += callee({ v: i }); return t }\n"
          "hot(3000) + wrong"),
      "4498500");
}

// within(level, scope, text): evaluates the text in a frame, from one of its
// scopes on.
JSValue evalWithin(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
  int32_t level = 0, scope = 0;
  if (argc < 3 || JS_ToInt32(ctx, &level, argv[0]) ||
      JS_ToInt32(ctx, &scope, argv[1])) {
    return JS_UNDEFINED;
  }
  const std::string text = valueToString(ctx, argv[2]);
  return JS_EvalInDebugScope(
      ctx, level, scope, text.c_str(), text.size(), "<within>");
}

// A loop that is interrupted is the place, whatever its first instruction is
// and also when none of them could be asked for otherwise; not the call before
// it, nor what comes behind it. So it is for code that was written and read,
// and every form of it can be written.
TEST_F(DebuggerTest, AnInterruptedLoopIsThePlaceInWrittenCode) {
  struct Seen {
    int total, wrong;
  } seen;
  const char *loops[] = {
      "while (true);",
      "for (;;) x;",
      "do x; while (true);",
      "for (;;) { x = null; }",
      "do { x = null; i = i + 1 | 0; if (i & 1) x = i; g.x = x; } while (true);",
      "while (true) i = i + 1 | 0;",
      "for (var k = 0; k >= 0; k = k + 1 & 1023) i = i + k | 0;",
  };
  const int forms[] = {-1, 0, JS_WRITE_OBJ_STRIP_SOURCE,
                       JS_WRITE_OBJ_STRIP_SOURCE | JS_WRITE_OBJ_PACK};
  JS_SetInterruptHandler(
      rt_,
      [](JSContext *ctx, void *opaque) {
        Seen *s = static_cast<Seen *>(opaque);
        JSDebugFrameInfo f;
        if (JS_GetFrameInfoAtLevel(ctx, 0, &f) == 0) s->wrong += f.line != 3;
        return ++s->total >= 100 ? 1 : 0;
      },
      &seen);
  for (const char *loop : loops) {
    const std::string code =
        std::string("function g() { return 0; }\nfunction f() { var i = g(), x = 1;\n") +
        loop + "\n  g(); return x; }\nf()";
    for (int form : forms) {
      seen = {0, 0};
      JSValue v = JS_Eval(ctx_, code.c_str(), code.size(), "<loop>",
                          JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
      ASSERT_FALSE(JS_IsException(v)) << loop;
      if (form >= 0) {
        size_t size = 0;
        uint8_t *written =
            JS_WriteObject(ctx_, &size, v, JS_WRITE_OBJ_BYTECODE | form);
        JS_FreeValue(ctx_, v);
        ASSERT_TRUE(written != nullptr) << loop << " " << form;
        v = JS_ReadObject(ctx_, written, size, JS_READ_OBJ_BYTECODE);
        js_free(ctx_, written);
        ASSERT_FALSE(JS_IsException(v)) << loop << " " << form;
      }
      v = JS_EvalFunction(ctx_, v);
      EXPECT_TRUE(JS_IsException(v)) << loop;
      JS_FreeValue(ctx_, JS_GetException(ctx_));
      EXPECT_EQ(seen.total, 100) << loop << " " << form;
      EXPECT_EQ(seen.wrong, 0) << loop << " " << form;
    }
  }
  JS_SetInterruptHandler(rt_, nullptr, nullptr);
}

// Code that a debugger evaluates belongs to the frame it ran in: neither it nor
// a function that it made can be saved.
TEST_F(DebuggerTest, AnEvaluationIsNeverSaved) {
  TraceState st;
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(
      ctx_, global, "within", JS_NewCFunction(ctx_, evalWithin, "within", 3));
  const char *made[] = {
      "within(1, 0, 'var fresh = 1')",
      "within(1, 0, '(function () { return arg; })')",
      "within(1, 0, '(function () { return hidden; })')",
  };
  for (const char *text : made) {
    const std::string code =
        std::string("(function outer(arg, hidden) { return function inner() { arg; "
                    "try { return ") +
        text + "; } catch (e) { return e.name; } } })(1, 2)()";
    JSValue v = JS_Eval(ctx_, code.c_str(), code.size(), "<saved>", 0);
    if (text == made[0]) {
      EXPECT_EQ(valueToString(ctx_, v), std::string("EvalError"));
    } else {
      size_t size = 0;
      EXPECT_TRUE(JS_IsFunction(ctx_, v));
      uint8_t *saved = JS_WriteObject(ctx_, &size, v, JS_WRITE_OBJ_BYTECODE);
      EXPECT_TRUE(saved == nullptr);
      js_free(ctx_, saved);
      JSValue error = JS_GetException(ctx_);
      EXPECT_EQ(valueToString(ctx_, error),
                std::string("TypeError: unsupported object class"));
      JS_FreeValue(ctx_, error);
    }
    JS_FreeValue(ctx_, v);
  }
  JS_FreeValue(ctx_, global);
}

// What an evaluation assigns to a variable of the frame that no closure has
// captured is its value afterwards.
TEST_F(DebuggerTest, EvaluationsChangeTheVariablesOfTheFrame) {
  TraceState st;
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(
      ctx_, global, "within", JS_NewCFunction(ctx_, evalWithin, "within", 3));
  JS_FreeValue(ctx_, global);
  EXPECT_EQ(
      evalToString(
          "function f(p) { let a = 2; { let b = 1;\n"
          "  within(1, 0, 'a = 55; b++; p = { v: a }; a += b');\n"
          "  return [a, b, p.v].join() } }\n"
          "f(3)"),
      "57,2,55");
}

// The function made by an evaluation has the variable for itself when the
// frame and the evaluation are gone.
TEST_F(DebuggerTest, AFunctionMadeByAnEvaluationOutlivesIt) {
  TraceState st;
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(
      ctx_, global, "within", JS_NewCFunction(ctx_, evalWithin, "within", 3));
  JS_FreeValue(ctx_, global);
  EXPECT_EQ(
      evalToString(
          "var keep;\n"
          "function f(p) { let a = { n: p };\n"
          "  within(1, 0, 'keep = () => { a = { n: a.n + 1 }; return a.n }');\n"
          "  return a.n }\n"
          "f(2)"),
      "2");
  JS_RunGC(rt_);
  EXPECT_EQ(evalToString("f(5); keep(); keep() + ',' + keep()"), "7,8");
}

// The scopes around code of eval say which text they are in.
TEST_F(DebuggerTest, TheScopesOfEvaluatedCodeNameTheirScripts) {
  TraceState st;
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(
      ctx_,
      global,
      "scripts",
      JS_NewCFunction(
          ctx_,
          [](JSContext *ctx, JSValueConst, int, JSValueConst *) {
            JSDebugScope *scopes;
            std::string out;
            uint32_t last = 0;
            const int n = JS_GetDebugScopes(ctx, 1, JS_UNDEFINED, &scopes);
            for (int i = 0; i < n; i++) {
              if (!scopes[i].end_line) continue;
              out += scopes[i].script == last ? "same " : "other ";
              last = scopes[i].script;
            }
            JS_FreeDebugScopes(ctx, scopes, n);
            return JS_NewString(ctx, out.c_str());
          },
          "scripts",
          0));
  JS_FreeValue(ctx_, global);
  EXPECT_EQ(
      evalToString(
          "function f(a) { return eval('let e = a; (function g() { return "
          "scripts() + e })()') }\n"
          "f(1)"),
      "other same other 1");
}

TEST_F(DebuggerTest, AnAsyncGeneratorShowsItsState) {
  JSValue g = eval("(async function* () { yield 1 })()");
  JSValue slots = JS_GetDebugInternals(ctx_, g);
  JSValue text = JS_JSONStringify(ctx_, slots, JS_UNDEFINED, JS_UNDEFINED);
  const char *s = JS_ToCString(ctx_, text);
  EXPECT_NE(std::string(s ? s : "").find("suspended"), std::string::npos);
  JS_FreeCString(ctx_, s);
  JS_FreeValue(ctx_, text);
  JS_FreeValue(ctx_, slots);
  JS_FreeValue(ctx_, g);
}

// Both an evaluation and one inside of it change the same variable: neither
// change is lost.
TEST_F(DebuggerTest, AnEvaluationInsideAnEvaluation) {
  TraceState st;
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(
      ctx_, global, "within", JS_NewCFunction(ctx_, evalWithin, "within", 3));
  JS_FreeValue(ctx_, global);
  EXPECT_EQ(
      evalToString(
          "function f() { let a = 'a', b = { t: 'b' };\n"
          "  within(1, 0, `a += 1; b = { t: b.t + 1 };\n"
          "    within(3, 0, 'a += 2; b = { t: b.t + 2 }');\n"
          "    a += 3; b = { t: b.t + 3 }`);\n"
          "  return a + ',' + b.t }\n"
          "f()"),
      "a123,b123");
}

// A name found nowhere in the scopes that are looked at is not that of a
// variable further in, and one of a variable that is gone is not that of
// another one further out.
TEST_F(DebuggerTest, EvaluatingFromAScopeOn) {
  TraceState st;
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(
      ctx_, global, "within", JS_NewCFunction(ctx_, evalWithin, "within", 3));
  JS_FreeValue(ctx_, global);
  EXPECT_EQ(
      evalToString(
          "function g() { let x = 'outer', seen = [];\n"
          "  { let x = 'inner';\n"
          "    for (let i = 0; i < 3; i++) seen.push(within(1, i, 'x')) }\n"
          "  return seen.join() }\n"
          "g()"),
      "inner,inner,outer"); // the loop, the block, the function
  EXPECT_EQ(
      evalToString(
          "var gone = 'global';\n"
          "function h() { var gone = 'local';\n"
          "  return (function () { try { return within(1, 0, 'gone') }\n"
          "    catch (e) { return String(e) } })() }\n"
          "h()"),
      "ReferenceError: gone is not defined");
}

// A variable before its declaration is seen as one without a value.
TEST_F(DebuggerTest, AVariableBeforeItsDeclaration) {
  TraceState st;
  JS_SetDebugTraceHandler(ctx_, traceCb, &st);
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(
      ctx_, global, "within", JS_NewCFunction(ctx_, evalWithin, "within", 3));
  JS_FreeValue(ctx_, global);
  EXPECT_EQ(
      evalToString(
          "function f() { let r;\n"
          "  try { r = within(1, 0, 'later') } catch (e) { r = e.name }\n"
          "  let later = 1; return r + later }\n"
          "f()"),
      "ReferenceError1");
}

// Nothing but the frame holds the object of a constructor that never reads
// `this`: it is there after the collections of what is evaluated in a pause.
TEST_F(DebuggerTest, AConstructorPausedKeepsItsObject) {
  JS_SetDebugTraceHandler(
      ctx_,
      [](JSContext *ctx, JSAtom, JSAtom, int, int, int flags, void *) {
        if (!(flags & JS_DEBUG_TRACE_DEBUGGER_STMT)) return 0;
        static const char text[] =
            "(function () { var keep = []; for (var i = 0; i < 20000; i++)"
            " keep.push({ i, me: keep }); collect(); collect();"
            " return keep.length })()";
        for (int level = 0; level < 2; level++) {
          JSValue v = JS_EvalInStackFrame(
              ctx, level, text, sizeof(text) - 1, "<expr>");
          EXPECT_EQ(valueToString(ctx, v), "20000");
          JS_FreeValue(ctx, v);
        }
        return 0;
      },
      nullptr);
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(
      ctx_, global, "collect",
      JS_NewCFunction(
          ctx_,
          [](JSContext *ctx, JSValueConst, int, JSValueConst *) -> JSValue {
            JS_RunGC(JS_GetRuntime(ctx));
            return JS_UNDEFINED;
          },
          "collect", 0));
  JS_FreeValue(ctx_, global);
  EXPECT_EQ(
      evalToString(
          "function Plain() { debugger }\n"
          "Plain.prototype.name = 'plain';\n"
          "class Base { constructor() { debugger } get name() { return 'base' } }\n"
          "class Derived extends Base { constructor() { super(); debugger } }\n"
          "class Field { v = 7; constructor() { debugger } }\n"
          "function make(C) { return new C() }\n"
          "var out = [];\n"
          "for (var i = 0; i < 3; i++) {\n"
          "  var a = make(Plain), b = make(Base), c = make(Derived), d = make(Field);\n"
          "  a.x = b.x = c.x = i;\n"
          "  out.push(a.name, b.name, c.name, d.v, a.x + b.x + c.x) }\n"
          "out.join()"),
      "plain,base,base,7,0,plain,base,base,7,3,plain,base,base,7,6");
}

// Without side effects: what the evaluation made itself may be changed, also
// while only a register holds it; what was there before may not.
TEST_F(DebuggerTest, WithoutSideEffectsNewObjectsCanChange) {
  evalToString("var old = new Set([1]), it = old.values()");
  const auto quiet = [&](const std::string &text) -> std::string {
    if (!JS_SetDebugSideEffects(rt_, false)) return "no";
    JSValue v = JS_Eval(ctx_, text.c_str(), text.size(), "", JS_EVAL_TYPE_GLOBAL);
    const bool stopped = JS_SetDebugSideEffects(rt_, true);
    std::string r = stopped ? "stopped" : JS_IsException(v) ? "exception" : valueToString(ctx_, v);
    if (JS_IsException(v)) JS_FreeValue(ctx_, JS_GetException(ctx_));
    JS_FreeValue(ctx_, v);
    return r;
  };
  EXPECT_EQ(quiet("new Set().add(1).size"), "1");
  EXPECT_EQ(quiet("new Date(5).setTime(6)"), "6");
  EXPECT_EQ(quiet("/a/.test('a')"), "true");
  EXPECT_EQ(quiet("[...[1, 2].values()].length"), "2");
  EXPECT_EQ(quiet("[...old.values()].length"), "1");
  EXPECT_EQ(quiet("old.add(2)"), "stopped");
  EXPECT_EQ(quiet("[...it]"), "stopped");
  EXPECT_EQ(quiet("(async function () { await 1 })()"), "stopped");
  EXPECT_EQ(quiet("(function () { let s = 0; for (const x of [1, 2]) s += x; return s })()"), "3");
  evalToString("/(o)/.exec('o')");
  EXPECT_EQ(quiet("/(n)/.exec('n')[1]"), "n");
  EXPECT_EQ(evalToString("RegExp.$1"), "o");
  EXPECT_EQ(evalToString("[...it].length + old.size"), "2");
}

// A part of the language that a host has written in JavaScript: its functions may change what is theirs, but only those that were named may be
// called, and what they are given is checked.
TEST_F(DebuggerTest, WithoutSideEffectsTheCodeOfAHostMayBeCalled) {
  const std::string layer =
      "(function () { var kept = {}, calls = 0; function helper(x) { calls++; kept.last = x; return x }\n"
      "return { open(x) { return helper(x) + 1 }, hidden() { return helper(1) }, bound() { if (!kept.f) { var f = function () { return 1 }; kept.f = f }"
      " return kept.f }, count() { return calls }, step() { this.at = 1; return 1 },\n"
      "each(l) { return l.map(function (x) { return helper(x) }).length }, direct(o) { return Reflect.apply(o.f, o, [1]) }, text(o) { return '' + o } } })";
  JSValue make = JS_Eval(ctx_, layer.c_str(), layer.size(), "", JS_EVAL_TYPE_GLOBAL);
  JS_SetQuietFunction(ctx_, make, JS_QUIET_CODE);
  JSValue host = JS_Call(ctx_, make, JS_UNDEFINED, 0, nullptr), global = JS_GetGlobalObject(ctx_);
  JS_FreeValue(ctx_, make);
  for (const char *name : {"open", "bound", "each", "direct", "text", "step"}) {
    JSValue f = JS_GetPropertyStr(ctx_, host, name);
    JS_SetQuietFunction(ctx_, f, strcmp(name, "step") ? JS_QUIET_CALL : JS_QUIET_RECEIVER);
    JS_FreeValue(ctx_, f);
  }
  JS_SetPropertyStr(ctx_, global, "host", host);
  JS_FreeValue(ctx_, global);
  evalToString("var list = [], count = 0, own = { toString() { count++; return '' } }");
  const auto quiet = [&](const std::string &text) -> std::string {
    if (!JS_SetDebugSideEffects(rt_, false)) return "no";
    JSValue v = JS_Eval(ctx_, text.c_str(), text.size(), "", JS_EVAL_TYPE_GLOBAL);
    const bool stopped = JS_SetDebugSideEffects(rt_, true);
    std::string r = stopped ? "stopped" : JS_IsException(v) ? "exception" : valueToString(ctx_, v);
    if (JS_IsException(v)) JS_FreeValue(ctx_, JS_GetException(ctx_));
    JS_FreeValue(ctx_, v);
    return r;
  };
  EXPECT_EQ(quiet("host.open(1)"), "2");
  EXPECT_EQ(quiet("host.each([1, 2])"), "2");
  EXPECT_EQ(quiet("host.bound()()"), "stopped");
  EXPECT_EQ(quiet("host.bound().x = 1"), "stopped");
  EXPECT_EQ(quiet("host.hidden()"), "stopped");
  EXPECT_EQ(quiet("[1].map(host.hidden)"), "stopped");
  EXPECT_EQ(quiet("host.step()"), "stopped");
  EXPECT_EQ(quiet("({ __proto__: host }).step()"), "1");
  EXPECT_EQ(quiet("host.direct({ f: list.push.bind(list) })"), "stopped");
  EXPECT_EQ(quiet("host.text({ toString: list.push.bind(list) })"), "stopped");
  EXPECT_EQ(quiet("host.text(own)"), "stopped");
  EXPECT_EQ(quiet("host.text({ toString() { return 'a' } })"), "a");
  EXPECT_EQ(evalToString("host.open = function open(x) { count++; return x }; list.length + count"), "0");
  EXPECT_EQ(quiet("host.open(1)"), "stopped");
  EXPECT_EQ(evalToString("count"), "0");
}

// A static member `name` belongs to the program; what an object is an instance of is what the source calls the class.
TEST_F(DebuggerTest, AClassKeepsItsNameWhateverItsStaticMembersAre) {
  const auto name = [&](const std::string &text) {
    JSValue v = JS_Eval(ctx_, text.c_str(), text.size(), "", JS_EVAL_TYPE_GLOBAL), n = JS_GetDebugClassName(ctx_, v);
    const std::string r = valueToString(ctx_, n);
    JS_FreeValue(ctx_, n);
    JS_FreeValue(ctx_, v);
    return r;
  };
  EXPECT_EQ(name("new (class A { static name = 'b' })"), "A");
  EXPECT_EQ(name("new (class A { static name() {} })"), "A");
  EXPECT_EQ(name("new (class\n$a1{ static get name() { throw 1 } })"), "$a1");
  EXPECT_EQ(name("new (class A extends Map { static name = 'b' })"), "A");
  EXPECT_EQ(name("new (class extendsA extends Array { static name = 'b'; constructor() { super() } })"), "extendsA");
  // without a name of its own it has the one it was given
  EXPECT_EQ(name("const C = class { }; new C"), "C");
  EXPECT_EQ(name("const D = class extends Map { }; new D"), "D");
  EXPECT_EQ(name("new (class { static name = 'b' })"), "b");
  EXPECT_EQ(name("new (class \\u0041b { })"), "Ab");
  EXPECT_EQ(name("new (class \u00e4b { })"), "\u00e4b");
}

#endif  // JS_ENABLE_DEBUGGER

}  // namespace
