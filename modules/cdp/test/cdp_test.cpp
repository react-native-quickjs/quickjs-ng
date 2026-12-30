/*
 * Copyright (c) Ammar Ahmed.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 *
 * Assertions are on the JSON text, deliberately. That text is the contract --
 * a frontend never sees anything else -- so a test that reached inside the
 * agent could pass while the wire format was wrong.
 */

#include "small-test.h"

extern "C" {
#include "quickjs-cdp.h"
#if QJS_EMBED
#include "quickjs-embed.h"
#endif
#ifdef QJS_HAVE_INTL
#include "../../intl/cpp/IntlModuleC.h"
#endif
}

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <mutex>
#include <thread>
#include <vector>

namespace {

class CDPTest : public ::testing::Test {
 protected:
  void SetUp() override {
    rt_ = JS_NewRuntime();
    ctx_ = JS_NewContext(rt_);
    agent_ = qjs_cdp_new(ctx_, 1, &CDPTest::collect, this);
    JS_SetContextOpaque(ctx_, this);
    JSValue global = JS_GetGlobalObject(ctx_);
    JS_SetPropertyStr(
        ctx_, global, "freeAgent",
        JS_NewCFunction(ctx_, freeAgent, "freeAgent", 0));
    JS_FreeValue(ctx_, global);
  }

  void TearDown() override {
    if (agent_ != nullptr) qjs_cdp_free(agent_);
    JS_FreeContext(ctx_);
    JS_FreeRuntime(rt_);
  }

  static void collect(
      void *opaque, void *session, const char *json, size_t len) {
    (void)session;
    auto *self = static_cast<CDPTest *>(opaque);
    if (getenv("CDP_TEST_LOG")) printf("  <- %.*s\n", (int)len, json);
    std::lock_guard<std::mutex> guard(self->lock_);
    self->sent_.emplace_back(json, len);
  }

  /* A program that ends its own debugging. */
  static JSValue freeAgent(JSContext *ctx, JSValue, int, JSValue *) {
    auto *self = static_cast<CDPTest *>(JS_GetContextOpaque(ctx));
    QJSCDPAgent *agent = self->agent_;
    self->agent_ = nullptr;
    qjs_cdp_free(agent);
    return JS_UNDEFINED;
  }

  /// Runs a program on this thread, where a pause is answered by the wait hook.
  int32_t run(const std::string &source, const char *name) {
    JSValue v = JS_Eval(
        ctx_, source.c_str(), source.size(), name, JS_EVAL_TYPE_GLOBAL);
    int32_t n = -1;
    if (JS_IsException(v))
      JS_FreeValue(ctx_, JS_GetException(ctx_));
    else
      JS_ToInt32(ctx_, &n, v);
    JS_FreeValue(ctx_, v);
    return n;
  }

  void send(const std::string &message) {
    qjs_cdp_send_message(agent_, this, message.c_str(), message.size());
    qjs_cdp_poll(agent_);
  }

  /// The reply to a request, given without its braces and id.
  std::string ask(const std::string &request) {
    const std::string id = std::to_string(++asked_);
    send(R"J({"id":)J" + id + "," + request + "}");
    return find(R"J({"id":)J" + id + ",");
  }

  /// The first objectId in a message, or "".
  static std::string objectId(const std::string &message) {
    const size_t at = message.find(R"J("objectId":")J");
    if (at == std::string::npos) return "";
    return message.substr(at + 12, message.find('"', at + 12) - at - 12);
  }

  /// The first scriptId in a message, or "".
  static std::string scriptId(const std::string &message) {
    const size_t at = message.find(R"J("scriptId":")J");
    if (at == std::string::npos) return "";
    return message.substr(at + 12, message.find('"', at + 12) - at - 12);
  }

  std::string hold(const char *expression) {
    return objectId(ask(
        std::string(R"J("method":"Runtime.evaluate","params":{"expression":")J") +
        expression + R"J(","objectGroup":"held"})J"));
  }

  std::string call(const std::string &params) {
    return ask(R"J("method":"Runtime.callFunctionOn","params":{)J" + params + "}");
  }

  void drain() {
    JSContext *ctx = nullptr;
    while (JS_IsJobPending(rt_))
      if (JS_ExecutePendingJob(rt_, &ctx) < 0)
        JS_FreeValue(ctx, JS_GetException(ctx));
  }

  /// The first message containing `needle`, or "" if none did.
  std::string find(const std::string &needle) {
    std::lock_guard<std::mutex> guard(lock_);
    for (const auto &m : sent_)
      if (m.find(needle) != std::string::npos) return m;
    return "";
  }

  bool waitFor(const std::string &needle) {
    for (int i = 0; i < 1000; i++) {
      if (!find(needle).empty()) return true;
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
  }

  static QJSCDPAgent *agentOf(CDPTest *t) { return t->agent_; }

  JSRuntime *rt_ = nullptr;
  JSContext *ctx_ = nullptr;
  QJSCDPAgent *agent_ = nullptr;
  std::mutex lock_;
  std::vector<std::string> sent_;
  int asked_ = 1000;
};

// A frontend talks to several agents at once, so refusing a method this one
// does not implement would answer on everyone else's behalf.
TEST_F(CDPTest, AMethodThisAgentDoesNotImplementIsLeftAlone) {
  EXPECT_FALSE(qjs_cdp_handles("Nonsense.method"));
  EXPECT_FALSE(qjs_cdp_handles("Runtime.addBinding"));
  EXPECT_TRUE(qjs_cdp_handles("Runtime.evaluate"));

  send(R"J({"id":1,"method":"Nonsense.method"})J");
  EXPECT_TRUE(find(R"J("id":1)J").empty());
}

// qjs_cdp_handles() is a second list of method names, and a second list drifts.
TEST_F(CDPTest, EveryAdvertisedMethodIsImplemented) {
  static const char *kAdvertised[] = {
      "Runtime.evaluate",
      "Runtime.callFunctionOn",
      "Runtime.getProperties",
      "Runtime.releaseObject",
      "Runtime.releaseObjectGroup",
      "Runtime.getHeapUsage",
      "Runtime.discardConsoleEntries",
      "Debugger.enable",
      "Debugger.disable",
      "Debugger.setBreakpointByUrl",
      "Debugger.removeBreakpoint",
      "Debugger.setBreakpointsActive",
      "Debugger.resume",
      "Debugger.stepOver",
      "Debugger.stepInto",
      "Debugger.stepOut",
      "Debugger.pause",
      "Debugger.evaluateOnCallFrame",
      "Debugger.setVariableValue",
      "Debugger.getScriptSource",
      "Debugger.setPauseOnExceptions",
      "Debugger.setAsyncCallStackDepth",
      "Debugger.setBlackboxPatterns",
      "Debugger.setBlackboxedRanges",
      "Debugger.setSkipAllPauses"};

  for (const char *method : kAdvertised) {
    EXPECT_TRUE(qjs_cdp_handles(method)) << method;
    sent_.clear();
    send(std::string(R"J({"id":99,"method":")J") + method + R"J("})J");
    // Something came back. Which reply is the business of the other tests;
    // silence here would mean the two lists had drifted apart.
    EXPECT_FALSE(find(R"J("id":99)J").empty()) << method;
  }
}

TEST_F(CDPTest, MalformedJsonDoesNotCrashOrReply) {
  send("{ this is not json");
  EXPECT_TRUE(find("\"id\"").empty());
}

TEST_F(CDPTest, EvaluateReturnsATypedRemoteObject) {
  send(
      R"J({"id":1,"method":"Runtime.evaluate","params":{"expression":"6*7"}})J");
  const std::string reply = find(R"J("id":1)J");
  EXPECT_NE(reply.find(R"J("type":"number")J"), std::string::npos);
  EXPECT_NE(reply.find(R"J("value":42)J"), std::string::npos);
}

TEST_F(CDPTest, AThrownErrorArrivesAsExceptionDetails) {
  send(
      R"J({"id":1,"method":"Runtime.evaluate","params":{"expression":"missing()"}})J");
  const std::string reply = find(R"J("id":1)J");
  EXPECT_NE(reply.find(R"J("exceptionDetails")J"), std::string::npos);
  EXPECT_NE(reply.find("ReferenceError"), std::string::npos);
}

TEST_F(CDPTest, GetPropertiesWalksAnObjectHeldByObjectId) {
  send(
      R"J({"id":1,"method":"Runtime.evaluate","params":{"expression":"({a:1,b:'two'})"}})J");
  const std::string evaluated = find(R"J("id":1)J");
  const size_t at = evaluated.find(R"J("objectId":")J");
  ASSERT_NE(at, std::string::npos);
  const std::string id =
      evaluated.substr(at + 12, evaluated.find('"', at + 12) - at - 12);

  send(
      R"J({"id":2,"method":"Runtime.getProperties","params":{"objectId":")J" +
      id + R"J("}})J");
  const std::string props = find(R"J("id":2)J");
  EXPECT_NE(props.find(R"J("name":"a")J"), std::string::npos);
  EXPECT_NE(props.find(R"J("name":"b")J"), std::string::npos);
  EXPECT_NE(props.find(R"J("value":"two")J"), std::string::npos);
}

TEST_F(CDPTest, ReleasingAnObjectGroupInvalidatesItsObjectIds) {
  send(
      R"J({"id":1,"method":"Runtime.evaluate","params":{"expression":"({})","objectGroup":"g"}})J");
  const std::string evaluated = find(R"J("id":1)J");
  const size_t at = evaluated.find(R"J("objectId":")J");
  ASSERT_NE(at, std::string::npos);
  const std::string id =
      evaluated.substr(at + 12, evaluated.find('"', at + 12) - at - 12);

  send(
      R"J({"id":2,"method":"Runtime.releaseObjectGroup","params":{"objectGroup":"g"}})J");
  send(
      R"J({"id":3,"method":"Runtime.getProperties","params":{"objectId":")J" +
      id + R"J("}})J");
  EXPECT_NE(find(R"J("id":3)J").find(R"J("error")J"), std::string::npos);
}

TEST_F(CDPTest, ScriptParsedIsAnnouncedAndTheSourceComesBack) {
  send(R"J({"id":1,"method":"Debugger.enable"})J");
  qjs_cdp_script_loaded(agent_, "app.js", "var x = 1;\n");
  EXPECT_NE(
      find("Debugger.scriptParsed").find(R"J("url":"app.js")J"),
      std::string::npos);

  const std::string script = scriptId(find("Debugger.scriptParsed"));
  send(
      R"J({"id":2,"method":"Debugger.getScriptSource","params":{"scriptId":")J" + script + "\"}}");
  EXPECT_NE(find(R"J("id":2)J").find("var x = 1"), std::string::npos);
}

TEST_F(CDPTest, AScriptThatTheEngineAnnouncedIsNotAnnouncedAgain) {
  send(R"J({"id":1,"method":"Debugger.enable"})J");
  const char source[] = "var once = 1;";
  JS_FreeValue(ctx_, JS_Eval(ctx_, source, strlen(source), "once.js", JS_EVAL_TYPE_GLOBAL));
  const std::string script = scriptId(find("Debugger.scriptParsed"));
  ASSERT_FALSE(script.empty());
  sent_.clear();
  EXPECT_EQ(std::to_string(qjs_cdp_script_loaded(agent_, "once.js", source)), script);
  EXPECT_TRUE(find("Debugger.scriptParsed").empty());

  // another text under that name is another script, and that one is known from then on
  const uint32_t other = qjs_cdp_script_loaded(agent_, "once.js", "var once = 2;");
  EXPECT_EQ(std::to_string(other), scriptId(find("Debugger.scriptParsed")));
  EXPECT_NE(std::to_string(other), script);
  sent_.clear();
  EXPECT_EQ(qjs_cdp_script_loaded(agent_, "once.js", "var once = 2;"), other);
  EXPECT_TRUE(find("Debugger.scriptParsed").empty());
}

// The engine notes where a script with a sourceURL starts, and forgets that with the script.
TEST_F(CDPTest, AFunctionKeepsItsPlaceWhenManyScriptsCameAndWent) {
  auto run = [this](const std::string &source) {
    JSEvalOptions options = {};
    options.version = JS_EVAL_OPTIONS_VERSION;
    options.eval_flags = JS_EVAL_TYPE_GLOBAL;
    options.filename = "many.js";
    options.line_num = 10;
    return JS_Eval2(ctx_, source.c_str(), source.size(), &options);
  };
  const JSValue f = run("(function f() { return new Error().stack })\n//# sourceURL=kept.js");
  ASSERT_TRUE(JS_IsFunction(ctx_, f));
  auto stack = [&] {
    JSValue v = JS_Call(ctx_, f, JS_UNDEFINED, 0, nullptr);
    const char *text = JS_ToCString(ctx_, v);
    std::string out = text ? text : "";
    JS_FreeCString(ctx_, text);
    JS_FreeValue(ctx_, v);
    return out;
  };
  const std::string before = stack();
  EXPECT_NE(before.find("kept.js:"), std::string::npos);
  for (int i = 0; i < 5000; i++)
    JS_FreeValue(ctx_, run("(() => " + std::to_string(i) + ")\n//# sourceURL=gone.js"));
  EXPECT_EQ(stack(), before);
  JS_FreeValue(ctx_, f);
}

TEST_F(CDPTest, ABreakpointSetBeforeItsScriptResolvesWhenTheScriptArrives) {
  send(R"J({"id":1,"method":"Debugger.enable"})J");
  send(
      R"J({"id":2,"method":"Debugger.setBreakpointByUrl","params":{"url":"late.js","lineNumber":0}})J");
  EXPECT_TRUE(find("Debugger.breakpointResolved").empty());

  qjs_cdp_script_loaded(agent_, "http://localhost/late.js", "var x = 1;\n");
  EXPECT_NE(
      find("Debugger.breakpointResolved").find(R"J("breakpointId":"1:0:0:late.js")J"),
      std::string::npos);
}

// --- pausing ---------------------------------------------------------------
//
// These run JavaScript on a second thread, because that is the only way to
// test the pause loop at all: while it is running, the thread that entered the
// engine is inside it and cannot also be driving the protocol.

class CDPPauseTest : public CDPTest {
 protected:
  static constexpr const char *kSource =
      "function add(x, y) {\n"
      "  var sum = x + y;\n"
      "  return sum;\n"
      "}\n"
      "var result = add(2, 3);\n";

  void runScriptOnAnotherThread() {
    thread_ = std::thread([this] {
      // The engine records the stack bounds of whichever thread created the
      // runtime, and refuses to run once it believes the stack is exhausted.
      // Entering from a second thread without this fails immediately with
      // "Maximum call stack size exceeded" -- on Linux always, on macOS never,
      // because there the two stacks happen to sit close enough together.
      JS_UpdateStackTop(rt_);
      JSValue v = JS_Eval(
          ctx_, kSource, strlen(kSource), "app.js", JS_EVAL_TYPE_GLOBAL);
      JS_FreeValue(ctx_, v);
      finished_ = true;
    });
  }

  int32_t readResult() {
    // Runs back on the test thread, after the script thread pointed the
    // engine's stack bounds at its own stack.
    JS_UpdateStackTop(rt_);
    JSValue v = JS_Eval(ctx_, "result", 6, "<check>", JS_EVAL_TYPE_GLOBAL);
    int32_t n = -1;
    JS_ToInt32(ctx_, &n, v);
    JS_FreeValue(ctx_, v);
    return n;
  }

  /// Queues without polling: while paused, the pause loop is the pump.
  void post(const std::string &message) {
    qjs_cdp_send_message(agent_, this, message.c_str(), message.size());
  }

  void breakOnLineTwoAndRun() {
    send(R"J({"id":1,"method":"Debugger.enable"})J");
    qjs_cdp_script_loaded(agent_, "app.js", kSource);
    send(
        R"J({"id":2,"method":"Debugger.setBreakpointByUrl","params":{"url":"app.js","lineNumber":1}})J");
    runScriptOnAnotherThread();
    ASSERT_TRUE(waitFor("Debugger.paused"));
  }

  std::thread thread_;
  std::atomic<bool> finished_{false};
};

TEST_F(CDPPauseTest, ABreakpointStopsTheProgramAndReportsTheStack) {
  breakOnLineTwoAndRun();

  const std::string paused = find("Debugger.paused");
  EXPECT_NE(paused.find(R"J("functionName":"add")J"), std::string::npos);
  EXPECT_NE(paused.find(R"J("hitBreakpoints":["1:1:0:app.js"])J"), std::string::npos);
  // CDP counts from zero, so `var sum = ...` on source line 2 is lineNumber 1.
  EXPECT_NE(paused.find(R"J("lineNumber":1)J"), std::string::npos);

  post(R"J({"id":3,"method":"Debugger.resume"})J");
  thread_.join();
  EXPECT_TRUE(waitFor("Debugger.resumed"));
  EXPECT_EQ(readResult(), 5);
}

TEST_F(CDPPauseTest, EvaluateOnCallFrameSeesTheFramesArguments) {
  breakOnLineTwoAndRun();

  post(
      R"J({"id":3,"method":"Debugger.evaluateOnCallFrame","params":{"callFrameId":"0","expression":"x + y"}})J");
  ASSERT_TRUE(waitFor(R"J("id":3)J"));
  EXPECT_NE(find(R"J("id":3)J").find(R"J("value":5)J"), std::string::npos);

  post(R"J({"id":4,"method":"Debugger.resume"})J");
  thread_.join();
  JS_UpdateStackTop(rt_); // the runtime is freed on this thread
}

// If the write does not reach the live frame, `result` comes back 5.
TEST_F(CDPPauseTest, SetVariableValueChangesWhatTheProgramComputes) {
  breakOnLineTwoAndRun();

  post(
      R"J({"id":3,"method":"Debugger.setVariableValue","params":{"callFrameId":"0","scopeNumber":0,"variableName":"y","newValue":{"value":40}}})J");
  ASSERT_TRUE(waitFor(R"J("id":3)J"));
  EXPECT_TRUE(find(R"J("id":3)J").find(R"J("error")J") == std::string::npos);

  post(R"J({"id":4,"method":"Debugger.resume"})J");
  thread_.join();
  EXPECT_EQ(readResult(), 42);
}

TEST_F(CDPPauseTest, DestroyingTheAgentWhilePausedDoesNotHang) {
  breakOnLineTwoAndRun();
  post(R"J({"id":3,"method":"Debugger.resume"})J");
  thread_.join();
  JS_UpdateStackTop(rt_); // the runtime is freed on this thread
  SUCCEED();
}

// --- on one thread, with the embedder's own way of waiting -----------------

class CDPWaitTest : public CDPTest {
 protected:
  void SetUp() override {
    CDPTest::SetUp();
    qjs_cdp_set_wait_hook(agent_, &CDPWaitTest::wait, this);
    send(R"J({"id":1,"method":"Debugger.enable"})J");
  }

  static void wait(void *opaque, bool paused) {
    auto *self = static_cast<CDPWaitTest *>(opaque);
    if (!paused) {
      self->ends_++;
      return;
    }
    self->waits_++;
    if (self->freeInPause_) {
      freeAgent(self->ctx_, JS_UNDEFINED, 0, nullptr);
      return;
    }
    const std::string message =
        self->answers_.empty() ? R"J({"id":99,"method":"Debugger.resume"})J"
                               : self->answers_.front();
    if (!self->answers_.empty()) self->answers_.erase(self->answers_.begin());
    qjs_cdp_send_message(
        self->agent_, self, message.c_str(), message.size());
  }

  int count(const char *text) {
    int n = 0;
    std::lock_guard<std::mutex> guard(lock_);
    for (const auto &m : sent_)
      if (m.find(text) != std::string::npos) n++;
    return n;
  }
  int pauses() { return count("Debugger.paused"); }

  void breakpoint(const char *condition) {
    qjs_cdp_script_loaded(agent_, "loop.js", kLoop);
    send(
        std::string(
            R"J({"id":2,"method":"Debugger.setBreakpointByUrl","params":{"url":"loop.js","lineNumber":2,"condition":")J") +
        condition + R"J("}})J");
  }

  static constexpr const char *kLoop =
      "var n = 0;\n"
      "for (var i = 0; i < 10; i++) {\n"
      "  n += i;\n"
      "}\n"
      "n;\n";
  std::vector<std::string> answers_;
  int waits_ = 0, ends_ = 0;
  bool freeInPause_ = false;
};

TEST_F(CDPWaitTest, TheHookIsAskedUntilTheProgramGoesOn) {
  answers_ = {
      R"J({"id":5,"method":"Debugger.evaluateOnCallFrame","params":{"callFrameId":"0","expression":"1 + 1"}})J"};
  EXPECT_EQ(run("debugger; 7", "stop.js"), 7);
  EXPECT_NE(find(R"J("id":5)J").find(R"J("value":2)J"), std::string::npos);
  EXPECT_EQ(waits_, 2);
  EXPECT_EQ(ends_, 1);
}

TEST_F(CDPWaitTest, AConditionDecidesWhetherABreakpointStops) {
  breakpoint("i == 3 || i == 7");
  EXPECT_EQ(run(kLoop, "loop.js"), 45);
  EXPECT_EQ(pauses(), 2);
}

TEST_F(CDPWaitTest, AConditionThatThrowsDoesNotStop) {
  breakpoint("nothing.here");
  EXPECT_EQ(run(kLoop, "loop.js"), 45);
  EXPECT_EQ(pauses(), 0);
}

TEST_F(CDPWaitTest, SkippingAllPausesSkipsThem) {
  breakpoint("");
  send(R"J({"id":3,"method":"Debugger.setSkipAllPauses","params":{"skip":true}})J");
  EXPECT_EQ(run(kLoop, "loop.js"), 45);
  EXPECT_EQ(pauses(), 0);
  send(R"J({"id":4,"method":"Debugger.setSkipAllPauses","params":{"skip":false}})J");
  EXPECT_EQ(run(kLoop, "loop.js"), 45);
  EXPECT_EQ(pauses(), 10);
}

TEST_F(CDPWaitTest, TheStatementDebuggerIsABreakpointToo) {
  send(R"J({"id":3,"method":"Debugger.setBreakpointsActive","params":{"active":false}})J");
  EXPECT_EQ(run("debugger; 7", "stop.js"), 7);
  EXPECT_EQ(pauses(), 0);
  send(R"J({"id":4,"method":"Debugger.setBreakpointsActive","params":{"active":true}})J");
  EXPECT_EQ(run("debugger; 7", "stop.js"), 7);
  EXPECT_EQ(pauses(), 1);
}

// The agent evaluates `this` for each frame of a pause: the next script does
// not get the places of that code.
TEST_F(CDPWaitTest, ABreakpointInTheScriptAfterAPause) {
  send(R"J({"id":3,"method":"Debugger.setBreakpointByUrl","params":{"url":"next.js","lineNumber":0}})J");
  run("debugger; 7", "first.js");
  EXPECT_EQ(pauses(), 1);
  EXPECT_EQ(run("let q = 7; q", "next.js"), 7);
  EXPECT_EQ(pauses(), 2);
}

// The agent compiles an older script again to find the places for a breakpoint:
// scripts that come later still count their lines from the start of their text.
TEST_F(CDPWaitTest, ABreakpointInAnOldScriptLeavesThePlacesOfLaterOnes) {
  const auto at10 = [&](const std::string &text) {
    JSEvalOptions o = {};
    o.version = JS_EVAL_OPTIONS_VERSION;
    o.eval_flags = JS_EVAL_TYPE_GLOBAL;
    o.filename = "page.html";
    o.line_num = 10;
    JS_FreeValue(ctx_, JS_Eval2(ctx_, text.c_str(), text.size(), &o));
  };
  at10("var old = 1;\n//# sourceURL=old.js");
  send(R"J({"id":2,"method":"Debugger.setBreakpointByUrl","params":{"url":"old.js","lineNumber":0}})J");
  ASSERT_NE(find(R"J("id":2)J").find("scriptId"), std::string::npos);
  for (int i = 0; i < 4; i++) {
    sent_.clear();
    at10("debugger;\n//# sourceURL=later" + std::to_string(i) + ".js");
    const std::string paused = find("Debugger.paused");
    const size_t at = paused.find(R"J("location":{)J");
    ASSERT_NE(at, std::string::npos);
    EXPECT_NE(paused.find(R"J("lineNumber":0,)J", at), std::string::npos)
        << paused.substr(at, 80);
  }
}

// A compiled script stops once where a breakpoint is on the statement.
TEST_F(CDPWaitTest, ABreakpointOnTheStatementDebuggerOfACompiledScript) {
  QJSCDPSession *s = qjs_cdp_connect(agent_, 0, this, nullptr, true);
  ASSERT_NE(s, nullptr);
  const auto tell = [&](const std::string &m) {
    qjs_cdp_dispatch(s, m.c_str(), m.size());
  };
  tell(R"J({"id":3,"method":"Runtime.enable"})J");
  send(R"J({"id":4,"method":"Debugger.setBreakpointByUrl","params":{"url":"stop.js","lineNumber":0}})J");
  tell(R"J({"id":5,"method":"Runtime.compileScript","params":{"expression":"debugger;","sourceURL":"stop.js","persistScript":true}})J");
  const std::string id = scriptId(find(R"J("id":5)J"));
  ASSERT_NE(id, "");
  tell(
      R"J({"id":6,"method":"Runtime.runScript","params":{"scriptId":")J" + id +
      R"J("}})J");
  EXPECT_EQ(pauses(), 1);
}

TEST_F(CDPWaitTest, AStatementThatStartsWithABracketHasItsColumn) {
  send(R"J({"id":3,"method":"Debugger.setBreakpointByUrl","params":{"url":"list.js","lineNumber":1}})J");
  run("var a = 1;\n  [a].length; 3", "list.js");
  EXPECT_NE(
      find("Debugger.paused").find(R"J("lineNumber":1,"columnNumber":2})J"),
      std::string::npos);
}

// As V8 has it: at the parenthesis if the name is a keyword, else at the name.
TEST_F(CDPWaitTest, ThePlaceOfACallOfAMember) {
  run("var o = { catch() { debugger; }, name() { debugger; } };\n"
      "o.catch(); o.name(); 1", "calls.js");
  EXPECT_NE(find(R"J("lineNumber":1,"columnNumber":7})J"), "");
  EXPECT_NE(find(R"J("lineNumber":1,"columnNumber":13})J"), "");
}

// A module is a script with bytes, and one with the same bytes is the same
// script. A place in it cannot be stopped at yet, and does not look as if.
TEST_F(CDPWaitTest, AModuleOfWebAssemblyIsAScript) {
  if (run("typeof WebAssembly === 'object' ? 1 : 0", "has.js") != 1) return;
  // one function without a body, and a name section that calls the module "m"
  run("var bytes = new Uint8Array([0,97,115,109,1,0,0,0, 1,4,1,96,0,0, 3,2,1,0,"
      " 10,4,1,2,0,11, 0,9,4,110,97,109,101,0,2,1,109]);\n"
      "new WebAssembly.Module(bytes); 1", "module.js");
  const std::string parsed = find("\"WebAssembly\"");
  ASSERT_NE(parsed, "");
  EXPECT_NE(parsed.find("wasm://wasm/m-"), std::string::npos) << parsed;
  EXPECT_NE(parsed.find(R"J("codeOffset":20)J"), std::string::npos) << parsed;
  EXPECT_NE(parsed.find(R"J("endColumn":35)J"), std::string::npos) << parsed;
  const size_t at = parsed.find(R"J("scriptId":")J") + 12;
  const std::string id = parsed.substr(at, parsed.find('"', at) - at);
  send(R"J({"id":31,"method":"Debugger.getScriptSource","params":{"scriptId":")J" + id + "\"}}");
  EXPECT_NE(find(R"J("id":31)J").find("AGFzbQEAAAABBAFgAAADAgEACgQBAgALAAkEbmFtZQACAW0="),
            std::string::npos) << find(R"J("id":31)J");
  send(R"J({"id":32,"method":"Debugger.setBreakpoint","params":{"location":{"scriptId":")J" + id +
       R"J(","lineNumber":0,"columnNumber":23}}})J");
  EXPECT_NE(find(R"J("id":32)J").find(R"J("columnNumber":23)J"), std::string::npos) << find(R"J("id":32)J");
  sent_.clear();
  run("new WebAssembly.Module(bytes); 1", "again.js");
  EXPECT_NE(find("\"WebAssembly\"").find(R"J("scriptId":")J" + id + "\""), std::string::npos);
}

// The buffer of a memory names the memory, which is what DevTools calls it; another buffer does not.
TEST_F(CDPWaitTest, TheBufferOfAMemoryNamesIt) {
  if (run("typeof WebAssembly === 'object' ? 1 : 0", "has.js") != 1) return;
  int id = 40;
  auto internals = [&](const std::string &code) {
    sent_.clear();
    const std::string n = std::to_string(id++), m = std::to_string(id++);
    send(R"J({"id":)J" + n + R"J(,"method":"Runtime.evaluate","params":{"expression":")J" + code + "\"}}");
    const std::string made = find("\"id\":" + n);
    const size_t at = made.find(R"J("objectId":")J") + 12;
    send(R"J({"id":)J" + m + R"J(,"method":"Runtime.getProperties","params":{"ownProperties":true,"objectId":")J" +
         made.substr(at, made.find('"', at) - at) + "\"}}");
    return find("\"id\":" + m);
  };
  const std::string held = internals("globalThis.held = new WebAssembly.Memory({ initial: 2 }); held.buffer");
  EXPECT_NE(held.find("[[WebAssemblyMemory]]"), std::string::npos) << held;
  EXPECT_NE(held.find("Memory(2)"), std::string::npos) << held;
  const std::string plain = internals("new ArrayBuffer(8)");
  EXPECT_NE(plain.find("[[ArrayBufferData]]"), std::string::npos) << plain;
  EXPECT_EQ(plain.find("[[WebAssemblyMemory]]"), std::string::npos) << plain;
}

// A module made before the debugger was enabled runs code that cannot stop: a breakpoint in it is refused, not shown as set.
// What another program started is not here: the frontend is told where to ask for it, also in what was started from there.
TEST_F(CDPWaitTest, AStackNamesTheOneOfAnotherProgramThatLedToIt) {
  static QJSCDPAgent *agent;
  static QJSCDPStackId stored;
  agent = agent_;
  send(R"J({"id":40,"method":"Debugger.setAsyncCallStackDepth","params":{"maxDepth":4}})J");
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(ctx_, global, "outer", JS_NewCFunction(ctx_, [](JSContext *ctx, JSValueConst, int, JSValueConst *) {
    QJSCDPStackId id = {5, "7.1", false};
    qjs_cdp_external_task_started(agent, &id);
    stored = qjs_cdp_store_stack(agent, ctx, "inner");
    qjs_cdp_external_task_finished(agent, &id);
    return JS_UNDEFINED;
  }, "outer", 0));
  JS_FreeValue(ctx_, global);
  run("function f() { outer(); } f(); 0", "stacks.js");
  ASSERT_NE(stored.id, 0u);
  send(R"J({"id":41,"method":"Debugger.getStackTrace","params":{"stackTraceId":{"id":")J" + std::to_string(stored.id) + "\"}}}");
  EXPECT_NE(find(R"J("id":41)J").find(R"J("parentId":{"id":"5","debuggerId":"7.1"})J"), std::string::npos) << find(R"J("id":41)J");
}

// The texts of scripts that no function is left of are kept up to the size that the frontend asks for, and a new frontend is not told of them.
TEST_F(CDPTest, AScriptWithoutFunctionsIsForgotten) {
  send(R"J({"id":1,"method":"Debugger.enable","params":{"maxScriptsCacheSize":3000}})J");
  std::vector<std::string> ids;
  for (int i = 0; i < 4; i++) {
    sent_.clear();
    run((i == 0 ? "function stays() {} 0;" : "0;") + std::string(1000, ' '), ("gone" + std::to_string(i) + ".js").c_str());
    const std::string parsed = find("Debugger.scriptParsed");
    const size_t at = parsed.find(R"J("scriptId":")J") + 12;
    ids.push_back(parsed.substr(at, parsed.find('"', at) - at));
  }
  send(R"J({"id":2,"method":"HeapProfiler.collectGarbage"})J");
  for (int i = 0; i < 4; i++) {
    send(R"J({"id":1)J" + std::to_string(i) + R"J(,"method":"Debugger.getScriptSource","params":{"scriptId":")J" + ids[i] + "\"}}");
    const std::string answer = find(R"J("id":1)J" + std::to_string(i));
    EXPECT_EQ(answer.find("scriptSource") != std::string::npos, i == 0 || i == 3) << answer;
  }
  send(R"J({"id":3,"method":"Debugger.disable"})J");
  sent_.clear();
  send(R"J({"id":4,"method":"Debugger.enable"})J");
  EXPECT_NE(find("gone0.js"), "");
  EXPECT_EQ(find("gone3.js"), "");
}

// A module is compiled without places to stop as long as nobody debugs. It gets them later, with its instances and those that it calls.
TEST_F(CDPWaitTest, AModuleFromBeforeTheDebuggerStops) {
  if (run("typeof WebAssembly === 'object' ? 1 : 0", "has.js") != 1) return;
  send(R"J({"id":30,"method":"Debugger.disable"})J");
  sent_.clear();
  // the module, where $0 at 23 is exported as "a"; and one that is not used yet
  run("var bytes = new Uint8Array([0,97,115,109,1,0,0,0, 1,4,1,96,0,0, 3,2,1,0, 7,5,1,1,97,0,0, 10,5,1,3,0,1,11]);\n"
      "var old = new WebAssembly.Instance(new WebAssembly.Module(bytes)).exports.a;\n"
      "var unused = new WebAssembly.Module(bytes);\n"
      "for (let i = 0; i < 100; i++) old(); 1", "module.js");
  send(R"J({"id":31,"method":"Debugger.enable"})J");
  const std::string parsed = find("\"WebAssembly\"");
  ASSERT_NE(parsed, "");
  const size_t at = parsed.find(R"J("scriptId":")J") + 12;
  const std::string id = parsed.substr(at, parsed.find('"', at) - at);
  send(R"J({"id":32,"method":"Debugger.setBreakpoint","params":{"location":{"scriptId":")J" + id + R"J(","lineNumber":0,"columnNumber":30}}})J");
  EXPECT_NE(find(R"J("id":32)J").find("\"actualLocation\""), std::string::npos) << find(R"J("id":32)J");
  const int before = pauses();
  run("old(); 0", "call.js");
  EXPECT_EQ(pauses(), before + 1);
  run("new WebAssembly.Instance(unused).exports.a(); 0", "late.js");
  EXPECT_EQ(pauses(), before + 2);
}

// The entries of a table know the code of their functions.
TEST_F(CDPWaitTest, AModuleFromBeforeTheDebuggerStopsInACallThroughATable) {
  if (run("typeof WebAssembly === 'object' ? 1 : 0", "has.js") != 1) return;
  send(R"J({"id":30,"method":"Debugger.disable"})J");
  sent_.clear();
  // $0 at 46 is the entry 0 of a table; $1, exported as "a", calls that
  run("var a = new WebAssembly.Instance(new WebAssembly.Module(new Uint8Array([0,97,115,109,1,0,0,0, 1,4,1,96,0,0, 3,3,2,0,0, 4,4,1,112,0,1,"
      " 7,5,1,1,97,0,1, 9,7,1,0,65,0,11,1,0, 10,13,2,3,0,1,11,7,0,65,0,17,0,0,11]))).exports.a;\n"
      "for (let i = 0; i < 100; i++) a(); 1", "module.js");
  send(R"J({"id":31,"method":"Debugger.enable"})J");
  const std::string parsed = find("\"WebAssembly\"");
  ASSERT_NE(parsed, "");
  const size_t at = parsed.find(R"J("scriptId":")J") + 12;
  const std::string id = parsed.substr(at, parsed.find('"', at) - at);
  send(R"J({"id":32,"method":"Debugger.setBreakpoint","params":{"location":{"scriptId":")J" + id + R"J(","lineNumber":0,"columnNumber":46}}})J");
  const int before = pauses();
  run("a(); 0", "call.js");
  EXPECT_EQ(pauses(), before + 1);
}

// While a function of the module runs its code stays: it stops from the next call from outside on.
TEST_F(CDPWaitTest, AModuleThatRunsStopsLater) {
  if (run("typeof WebAssembly === 'object' ? 1 : 0", "has.js") != 1) return;
  send(R"J({"id":30,"method":"Debugger.disable"})J");
  sent_.clear();
  JSValue global = JS_GetGlobalObject(ctx_);
  static QJSCDPAgent *agent;
  agent = agent_;
  JS_SetContextOpaque(ctx_, static_cast<CDPTest *>(this));
  JS_SetPropertyStr(ctx_, global, "enable", JS_NewCFunction(ctx_, [](JSContext *ctx, JSValueConst, int, JSValueConst *) {
    const std::string m = R"J({"id":31,"method":"Debugger.enable"})J";
    qjs_cdp_send_message(agent, JS_GetContextOpaque(ctx), m.c_str(), m.size());
    return JS_UNDEFINED;
  }, "enable", 0));
  JS_FreeValue(ctx_, global);
  // import m.f; export "a" of $1: call $0, nop
  EXPECT_EQ(run("var on = true, a = new WebAssembly.Instance(new WebAssembly.Module(new Uint8Array([0,97,115,109,1,0,0,0, 1,4,1,96,0,0,"
      " 2,7,1,1,109,1,102,0,0, 3,2,1,0, 7,5,1,1,97,0,1, 10,7,1,5,0,16,0,1,11])), {m: {f() { if (on) enable(); on = false; }}}).exports.a; a(); 5", "runs.js"), 5);
  const std::string parsed = find("\"WebAssembly\"");
  ASSERT_NE(parsed, "");
  const size_t at = parsed.find(R"J("scriptId":")J") + 12;
  const std::string id = parsed.substr(at, parsed.find('"', at) - at);
  send(R"J({"id":32,"method":"Debugger.setBreakpoint","params":{"location":{"scriptId":")J" + id + R"J(","lineNumber":0,"columnNumber":41}}})J");
  const int before = pauses();
  run("a(); 0", "again.js");
  EXPECT_EQ(pauses(), before + 1);
}

// A trap, and an exception that the module catches, stop where they are thrown; "never pause here" is for that place alone.
TEST_F(CDPWaitTest, AnExceptionInWebAssemblyStopsWhereItIsThrown) {
  if (run("typeof WebAssembly === 'object' ? 1 : 0", "has.js") != 1) return;
  // export "a" of $0: nop, unreachable at 31
  run("var trap = new WebAssembly.Instance(new WebAssembly.Module(new Uint8Array([0,97,115,109,1,0,0,0, 1,4,1,96,0,0,"
      " 3,2,1,0, 7,5,1,1,97,0,0, 10,6,1,4,0,1,0,11]))).exports.a; 1", "trap.js");
  const std::string parsed = find("\"WebAssembly\"");
  ASSERT_NE(parsed, "");
  const size_t at = parsed.find(R"J("scriptId":")J") + 12;
  const std::string id = parsed.substr(at, parsed.find('"', at) - at);
  send(R"J({"id":3,"method":"Debugger.setPauseOnExceptions","params":{"state":"all"}})J");
  run("try { trap() } catch {} 1", "one.js");
  EXPECT_EQ(pauses(), 1);
  std::string paused = find("Debugger.paused");
  EXPECT_NE(paused.find(R"J("columnNumber":31})J"), std::string::npos) << paused;
  EXPECT_NE(paused.find(R"J("uncaught":false)J"), std::string::npos) << paused;
  sent_.clear();
  run("trap()", "two.js");
  EXPECT_NE(find("Debugger.paused").find(R"J("uncaught":true)J"), std::string::npos);
  const auto never = [&](const char *n, const char *col) {
    send(std::string(R"J({"id":)J") + n + R"J(,"method":"Debugger.setBreakpoint","params":{"location":{"scriptId":")J" + id +
         R"J(","lineNumber":0,"columnNumber":)J" + col + R"J(},"condition":"false"}})J");
    sent_.clear();
    run("try { trap() } catch {} 1", "three.js");
    return find("Debugger.paused") != "";
  };
  EXPECT_TRUE(never("4", "30"));
  EXPECT_FALSE(never("5", "31"));
  // a tag, and a function that throws it inside of a try_table with catch_all
  run("var caught = new WebAssembly.Instance(new WebAssembly.Module(new Uint8Array([0,97,115,109,1,0,0,0, 1,4,1,96,0,0,"
      " 3,2,1,0, 13,3,1,0,0, 7,5,1,1,97,0,0, 10,15,1,13,0,2,64,31,64,1,2,0,8,0,11,11,11]))).exports.a; 1", "catch.js");
  sent_.clear();
  EXPECT_EQ(run("caught(); 7", "four.js"), 7);
  paused = find("Debugger.paused");
  EXPECT_NE(paused.find("\"exception\""), std::string::npos);
  EXPECT_NE(paused.find(R"J("uncaught":false)J"), std::string::npos) << paused;
}

// Functions of WebAssembly are frames between those of JavaScript, also behind a call that returns for its function, and a breakpoint stops in one.
TEST_F(CDPWaitTest, ABreakpointInWebAssemblyStopsWithItsFrames) {
  if (run("typeof WebAssembly === 'object' ? 1 : 0", "has.js") != 1) return;
  // import m.f; $func1: nop, call 0; $func2 "tail": return_call 1; $func3 "main": call 2, nop
  run("var bytes = new Uint8Array([0,97,115,109,1,0,0,0, 1,4,1,96,0,0, 2,7,1,1,109,1,102,0,0, 3,4,3,0,0,0,"
      " 7,8,1,4,109,97,105,110,0,3, 10,18,3, 5,0,1,16,0,11, 4,0,18,1,11, 5,0,16,2,1,11]);\n"
      "var shown = 0, made = new WebAssembly.Instance(new WebAssembly.Module(bytes),"
      " {m: {f: function inJS() { debugger; shown++; }}}); 1", "module.js");
  const std::string parsed = find("\"WebAssembly\"");
  ASSERT_NE(parsed, "");
  const size_t at = parsed.find(R"J("scriptId":")J") + 12;
  const std::string id = parsed.substr(at, parsed.find('"', at) - at);
  // a place in front of the functions is no place in one
  send(R"J({"id":33,"method":"Debugger.setBreakpoint","params":{"location":{"scriptId":")J" + id +
       R"J(","lineNumber":0,"columnNumber":8}}})J");
  EXPECT_NE(find(R"J("id":33)J").find("Could not resolve breakpoint"), std::string::npos);
  // the byte of the first nop
  send(R"J({"id":32,"method":"Debugger.setBreakpoint","params":{"location":{"scriptId":")J" + id +
       R"J(","lineNumber":0,"columnNumber":44}}})J");
  ASSERT_NE(find(R"J("id":32)J").find(R"J("columnNumber":44)J"), std::string::npos) << find(R"J("id":32)J");
  sent_.clear();
  EXPECT_EQ(run("made.exports.main(); shown", "call.js"), 1);
  EXPECT_EQ(pauses(), 2);
  const std::string first = find("Debugger.paused");
  const size_t inner = first.find("\"$func1\""), outer = first.find("\"$main\"");
  EXPECT_NE(inner, std::string::npos) << first;
  EXPECT_NE(outer, std::string::npos);
  EXPECT_LT(inner, outer);
  EXPECT_EQ(first.find("$func2"), std::string::npos);
  EXPECT_NE(first.find(R"J("lineNumber":0,"columnNumber":44)J"), std::string::npos) << first;
  std::string second;
  for (const std::string &m : sent_)
    if (m.find("\"inJS\"") != std::string::npos) second = m;
  EXPECT_LT(second.find("\"inJS\""), second.find("\"$func1\"")) << second;
  EXPECT_LT(second.find("\"$func1\""), second.find("\"$main\""));
}

// The values of a frame of WebAssembly are in its scopes, and expressions and conditions know their names.
TEST_F(CDPWaitTest, AFrameOfWebAssemblyHasScopesAndEvaluations) {
  if (run("typeof WebAssembly === 'object' ? 1 : 0", "has.js") != 1) return;
  // global 7; "f" (i32 $x, i32) -> i32: local.get 0, i32.const 5, i32.add at 47; the names $x and, for the other one, none
  run("var f = new WebAssembly.Instance(new WebAssembly.Module(new Uint8Array([0,97,115,109,1,0,0,0, 1,7,1,96,2,127,127,1,127,"
      " 3,2,1,0, 6,6,1,127,0,65,7,11, 7,7,1,3,102,117,110,0,0, 10,9,1,7,0,32,0,65,5,106,11,"
      " 0,13,4,110,97,109,101,2,6,1,0,1,0,1,120]))).exports.fun; 1", "module.js");
  const std::string parsed = find("\"WebAssembly\"");
  ASSERT_NE(parsed, "");
  const size_t at = parsed.find(R"J("scriptId":")J") + 12;
  const std::string id = parsed.substr(at, parsed.find('"', at) - at);
  send(R"J({"id":3,"method":"Debugger.setBreakpoint","params":{"location":{"scriptId":")J" + id +
       R"J(","lineNumber":0,"columnNumber":47},"condition":"$x.value == 3 && stack[1].value == 5"}})J");
  ASSERT_NE(find(R"J("id":3)J").find(R"J("columnNumber":47)J"), std::string::npos) << find(R"J("id":3)J");
  answers_ = {
      R"J({"id":5,"method":"Debugger.evaluateOnCallFrame","params":{"callFrameId":"0","returnByValue":true,"expression":"[$x.value, locals[1].value, stack[0].type, $global0.value, Object.keys(locals), Object.keys(functions), typeof $fun, typeof JSON].join()"}})J",
      R"J({"id":6,"method":"Debugger.evaluateOnCallFrame","params":{"callFrameId":"0","expression":"$x"}})J",
      R"J({"id":7,"method":"Debugger.evaluateOnCallFrame","params":{"callFrameId":"0","throwOnSideEffect":true,"expression":"$x.value + 1"}})J",
      R"J({"id":8,"method":"Debugger.evaluateOnCallFrame","params":{"callFrameId":"0","throwOnSideEffect":true,"expression":"globalThis.seen = 1"}})J",
      R"J({"id":9,"method":"Debugger.evaluateOnCallFrame","params":{"callFrameId":"0","expression":"$y"}})J",
      R"J({"id":10,"method":"Debugger.setVariableValue","params":{"callFrameId":"0","scopeNumber":1,"variableName":"$x","newValue":{"value":4}}})J",
      R"J({"id":11,"method":"Runtime.evaluate","params":{"expression":"new Error('here').stack"}})J"};
  EXPECT_EQ(run("f(2, 0) + f(3, 9)", "call.js"), 15);
  const std::string paused = find("Debugger.paused");
  EXPECT_NE(paused.find(R"J("type":"wasm-expression-stack")J"), std::string::npos) << paused;
  EXPECT_NE(paused.find(R"J("className":"Locals")J"), std::string::npos) << paused;
  EXPECT_NE(find(R"J("id":5)J").find("3,9,i32,7,$x,$var1,$fun,function,object"), std::string::npos) << find(R"J("id":5)J");
  EXPECT_NE(find(R"J("id":6)J").find(R"J("subtype":"wasmvalue")J"), std::string::npos) << find(R"J("id":6)J");
  EXPECT_NE(find(R"J("id":6)J").find(R"J("description":"i32")J"), std::string::npos);
  EXPECT_NE(find(R"J("id":7)J").find(R"J("value":4)J"), std::string::npos) << find(R"J("id":7)J");
  EXPECT_NE(find(R"J("id":8)J").find("side-effect"), std::string::npos) << find(R"J("id":8)J");
  EXPECT_NE(find(R"J("id":9)J").find("$y is not defined"), std::string::npos) << find(R"J("id":9)J");
  EXPECT_NE(find(R"J("id":10)J").find("error"), std::string::npos) << find(R"J("id":10)J");
  EXPECT_NE(find(R"J("id":11)J").find("wasm-function[0]"), std::string::npos) << find(R"J("id":11)J");
}

// A breakpoint on the line of a loop stops in front of it, and in each turn only where the variable itself is asked for.
TEST_F(CDPWaitTest, ABreakpointOnTheLineOfALoopStopsOnce) {
  send(R"J({"id":3,"method":"Debugger.setBreakpointByUrl","params":{"url":"once.js","lineNumber":1}})J");
  send(R"J({"id":4,"method":"Debugger.setBreakpointByUrl","params":{"url":"in.js","lineNumber":1}})J");
  send(R"J({"id":5,"method":"Debugger.setBreakpointByUrl","params":{"url":"turns.js","lineNumber":1,"columnNumber":11}})J");
  EXPECT_EQ(run("var n = 0;\nfor (const v of [1, 2, 3]) n += v;\nn", "once.js"), 6);
  EXPECT_EQ(pauses(), 1);
  EXPECT_EQ(run("var n = 0;\nfor (const [k] in {a: 1, b: 2}) n++;\nn", "in.js"), 2);
  EXPECT_EQ(pauses(), 2);
  EXPECT_EQ(run("var n = 0;\nfor (const v of [1, 2, 3]) n += v;\nn", "turns.js"), 6);
  EXPECT_EQ(pauses(), 5);
}

#if !defined(QJS_CDP_WASM_TEXT) || QJS_CDP_WASM_TEXT
// The text of a module: names, a label where one is used, numbers, and where each line starts.
TEST_F(CDPWaitTest, AModuleOfWebAssemblyHasAText) {
  if (run("typeof WebAssembly === 'object' ? 1 : 0", "has.js") != 1) return;
  run("new WebAssembly.Module(new Uint8Array([0,97,115,109,1,0,0,0, 1,6,1,96,1,127,1,127, 2,7,1,1,109,1,102,0,0, 3,2,1,0, 5,3,1,0,1,"
      " 7,8,1,4,109,34,105,110,0,1, 10,37,1,35,1,1,124, 2,64,32,0,13,0,3,64,11,11, 68,154,153,153,153,153,153,185,63,33,1,"
      " 32,0,40,0,4,26, 32,0,16,0, 11])); 1", "module.js");
  const std::string parsed = find("\"WebAssembly\"");
  ASSERT_NE(parsed, "");
  const size_t at = parsed.find(R"J("scriptId":")J") + 12;
  send(R"J({"id":3,"method":"Debugger.disassembleWasmModule","params":{"scriptId":")J" + parsed.substr(at, parsed.find('"', at) - at) + R"J("}})J");
  const std::string text = find(R"J("id":3)J");
  for (const char *part : {R"J("(module","  (func $m.f (;0;) (import \"m\" \"f\") (param i32) (result i32))","  (memory $memory0 1)",)J",
                           R"J("  (func $m_in (;1;) (export \"m\\\"in\") (param $var0 i32) (result i32)","    (local $var1 f64)","    block $label0",)J",
                           R"J("      local.get $var0","      br_if $label0","      loop","      end","    end $label0","    f64.const 0.1",)J",
                           R"J("    i32.load offset=4 align=1","    drop","    local.get $var0","    call $m.f","  )",")"])J",
                           R"J("bytecodeOffsets":[0,19,32,48,48,51,)J", R"J("totalNumberOfLines":20)J", R"J("functionBodyOffsets":[51,83])J"})
    EXPECT_NE(text.find(part), std::string::npos) << part << "\n" << text;
  EXPECT_EQ(text.find("streamId"), std::string::npos);
}

// Nobody has checked the section with the names: the answer is JSON whatever is in it. A name that is not UTF-8 is none.
TEST_F(CDPWaitTest, DamagedNamesOfAModuleLeaveItsTextReadable) {
  if (run("typeof WebAssembly === 'object' ? 1 : 0", "has.js") != 1) return;
  run("new WebAssembly.Module(new Uint8Array([0,97,115,109,1,0,0,0, 1,4,1,96,0,0, 3,6,5,0,0,0,0,0, 10,21,5, 7,1,2,127,32,0,26,11, 2,0,11, 2,0,11, 2,0,11, 2,0,11,"
      " 0,46, 4,110,97,109,101, 0,3,2,255,65, 1,22,5, 0,2,195,40, 1,3,65,0,66, 2,3,34,10,92, 3,3,237,160,128, 4,0, 2,10,1,0,2, 1,1,120, 0,2,192,128])); 1", "module.js");
  const std::string parsed = find("\"WebAssembly\"");
  ASSERT_NE(parsed, "");
  const size_t at = parsed.find(R"J("scriptId":")J") + 12;
  send(R"J({"id":3,"method":"Debugger.disassembleWasmModule","params":{"scriptId":")J" + parsed.substr(at, parsed.find('"', at) - at) + R"J("}})J");
  const std::string text = find(R"J("id":3)J");
  for (const char *part : {R"J("(module","  (func $func0","    (local $var0 i32)","    (local $x i32)","    local.get $var0","    drop","  )",)J",
                           R"J("  (func $A\u0000B (;1;)","  )","  (func $\"\u000a\\ (;2;)","  )","  (func $func3","  )","  (func $func4","  )",")"])J",
                           R"J("totalNumberOfLines":16)J"})
    EXPECT_NE(text.find(part), std::string::npos) << part << "\n" << text;
  for (const char c : text) EXPECT_TRUE(c >= 32 && c < 127);
  const JSValue read = JS_ParseJSON(ctx_, text.c_str(), text.size(), "answer");
  EXPECT_FALSE(JS_IsException(read));
  JS_FreeValue(ctx_, read);
}

// A long text comes in parts, each from the start of a function, until one is empty.
TEST_F(CDPWaitTest, TheTextOfALargeModuleComesInParts) {
  if (run("typeof WebAssembly === 'object' ? 1 : 0", "has.js") != 1) return;
  run("const leb = n => [n & 127 | 128, n >> 7 & 127 | 128, n >> 14], body = [...leb(60002), 0, ...Array(60000).fill(1), 11];"
      "new WebAssembly.Module(new Uint8Array([0,97,115,109,1,0,0,0, 1,4,1,96,0,0, 3,4,3,0,0,0, 10,...leb(180016),3,...body,...body,...body])); 1", "large.js");
  const std::string parsed = find("\"WebAssembly\"");
  ASSERT_NE(parsed, "");
  const size_t at = parsed.find(R"J("scriptId":")J") + 12;
  send(R"J({"id":3,"method":"Debugger.disassembleWasmModule","params":{"scriptId":")J" + parsed.substr(at, parsed.find('"', at) - at) + R"J("}})J");
  const std::string more = R"J(,"method":"Debugger.nextWasmDisassemblyChunk","params":{"streamId":"0"}})J";
  for (const char *id : {"4", "5", "6"}) send(std::string(R"J({"id":)J") + id + more);
  auto lines = [&](const std::string &m) {
    int n = 0;
    for (size_t i = m.find("    nop"); i != std::string::npos; i = m.find("    nop", i + 1)) n++;
    return n;
  };
  const std::string first = find(R"J("id":3)J"), second = find(R"J("id":4)J");
  EXPECT_NE(first.find(R"J("streamId":"0")J"), std::string::npos);
  EXPECT_NE(first.find(R"J("totalNumberOfLines":180008)J"), std::string::npos);
  EXPECT_EQ(lines(first), 120000);
  EXPECT_EQ(lines(second), 60000);
  EXPECT_NE(second.find(R"J("lines":["  (func $func2",)J"), std::string::npos);
  EXPECT_NE(find(R"J("id":5)J").find(R"J("lines":[])J"), std::string::npos) << find(R"J("id":5)J");
  EXPECT_NE(find(R"J("id":6)J").find("No chunks available"), std::string::npos) << find(R"J("id":6)J");
}
#endif

static int hits(const std::string &profile, const std::string &name) {
  const size_t at = profile.find("\"functionName\":\"" + name + "\"");
  const size_t hit = profile.find("\"hitCount\":", at);
  return at == std::string::npos ? -1 : atoi(profile.c_str() + hit + 11);
}

// A CPU profile has the functions of WebAssembly with their time, compiled ones and those the debugger can stop in, and what they call.
// The one with the loop is too long to be compiled into its caller.
static const char wasm_program[] =
    "var bytes = new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,127,1,127,2,7,1,1,113,1,102,0,0,3,3,2,0,0,7,14,2,3,114,117,110,0,2,4,115,112,105,110,0,1,10,253,4,2,241,4,1,1,127,...Array(600).fill(1),3,64,32,1,32,0,106,33,1,32,0,65,1,107,34,0,13,0,11,32,1,11,8,0,32,0,16,0,16,1,11,0,14,4,110,97,109,101,1,7,1,1,4,115,112,105,110]);\n"
    "function busy(n) { let x = 0; for (let i = 0; i < 200000; i++) x += i ^ n; return x & 0; }\n"
    "var made = new WebAssembly.Instance(new WebAssembly.Module(bytes), {q: {f: function inJS(n) { return n + busy(n); }}}); 1";

static void expect_wasm_profile(const std::string &p) {
  const size_t at = p.find("\"functionName\":\"spin\"");
  ASSERT_NE(at, std::string::npos) << p;
  EXPECT_EQ(p.find("\"url\":\"wasm://wasm/", at), p.find("\"url\":", at)) << p;
  EXPECT_EQ(p.find("\"lineNumber\":0,\"columnNumber\":52", at), p.find("\"lineNumber\":", at)) << p;
  EXPECT_GT(hits(p, "spin"), 10) << p;
  EXPECT_LT(hits(p, "caller"), hits(p, "spin") / 4 + 5) << p;
  EXPECT_GE(hits(p, "wasm-function[2]"), 0) << p;
  EXPECT_GE(hits(p, "js-to-wasm"), 0) << p;
  EXPECT_GE(hits(p, "wasm-to-js"), 0) << p;
  EXPECT_GE(hits(p, "inJS"), 0) << p;
  EXPECT_GT(hits(p, "busy"), 0) << p;
}

TEST_F(CDPTest, AProfileHasTheFunctionsOfWebAssembly) {
  if (run("typeof WebAssembly === 'object' ? 1 : 0", "has.js") != 1) return;
  run(wasm_program, "module.js");
  send(R"J({"id":40,"method":"Profiler.enable"})J");
  send(R"J({"id":41,"method":"Profiler.setSamplingInterval","params":{"interval":200}})J");
  send(R"J({"id":42,"method":"Profiler.start"})J");
  run("(function caller() { for (let i = 0; i < 20; i++) made.exports.run(5000000); return 1; })()", "call.js");
  send(R"J({"id":43,"method":"Profiler.stop"})J");
  expect_wasm_profile(find(R"J("id":43)J"));

  // each call is much shorter than the interval, and most of the time is still that of the functions
  sent_.clear();
  send(R"J({"id":44,"method":"Profiler.start"})J");
  run("(function caller() { for (let i = 0; i < 4000; i++) made.exports.spin(20000); return 1; })()", "call.js");
  send(R"J({"id":45,"method":"Profiler.stop"})J");
  const std::string p = find(R"J("id":45)J");
  EXPECT_GT(hits(p, "spin"), 10) << p;
  EXPECT_LT(hits(p, "caller"), hits(p, "spin") / 4 + 5) << p;
}

TEST_F(CDPWaitTest, AProfileHasTheFunctionsOfInterpretedWebAssembly) {
  if (run("typeof WebAssembly === 'object' ? 1 : 0", "has.js") != 1) return;
  run(wasm_program, "module.js");
  send(R"J({"id":40,"method":"Profiler.enable"})J");
  send(R"J({"id":41,"method":"Profiler.setSamplingInterval","params":{"interval":200}})J");
  send(R"J({"id":42,"method":"Profiler.start"})J");
  run("(function caller() { for (let i = 0; i < 20; i++) made.exports.run(200000); return 1; })()", "call.js");
  send(R"J({"id":43,"method":"Profiler.stop"})J");
  expect_wasm_profile(find(R"J("id":43)J"));
}

// A variable that the frame has no place for: the error comes from the code that declares it, a frame of its own.
TEST_F(CDPWaitTest, ARefusedVariableIsAnErrorOfTheEvaluation) {
  send(R"J({"id":70,"method":"Debugger.enable"})J");
  answers_ = {R"J({"id":71,"method":"Debugger.evaluateOnCallFrame","params":{"callFrameId":"0","expression":"var fresh = 1"}})J",
              R"J({"id":72,"method":"Debugger.evaluateOnCallFrame","params":{"callFrameId":"0","expression":"typeof fresh"}})J"};
  run("function outer(arg) { return function inner() { arg; debugger; } } outer(1)(); 1", "refused.js");
  const std::string r = find(R"J("id":71)J");
  EXPECT_NE(r.find("EvalError: Identifier 'fresh' cannot be declared"), std::string::npos) << r;
  const size_t own = std::min(r.find("    at eval"), r.find("    at <eval>")), caller = r.find("    at inner");
  EXPECT_NE(own, std::string::npos) << r;
  EXPECT_TRUE(caller != std::string::npos && own < caller) << r;
  EXPECT_NE(find(R"J("id":72)J").find("undefined"), std::string::npos) << find(R"J("id":72)J");
}

// What the end of a block calls for a `using` has the place of the value, and so has the check of the value.
TEST_F(CDPWaitTest, AResourceHasThePlaceOfItsValue) {
  send(R"J({"id":80,"method":"Debugger.enable"})J");
  send(R"J({"id":81,"method":"Runtime.evaluate","params":{"expression":"(function closes() {\n  using   x = { [Symbol.dispose]() { throw new Error('d'); } };\n})()"}})J");
  EXPECT_NE(find(R"J("id":81)J").find(":2:15)"), std::string::npos) << find(R"J("id":81)J");
  send(R"J({"id":82,"method":"Runtime.evaluate","params":{"expression":"(function checks() {\n  using   x = 5;\n})()"}})J");
  EXPECT_NE(find(R"J("id":82)J").find(":2:15)"), std::string::npos) << find(R"J("id":82)J");
}

// The error of a variable that a statement reads before it does anything else is at the statement, in an arrow function at its expression.
TEST_F(CDPWaitTest, AFirstReadHasThePlaceOfItsStatement) {
  send(R"J({"id":90,"method":"Debugger.enable"})J");
  int id = 91;
  auto column = [&](const std::string &code) {
    sent_.clear();
    send(R"J({"id":)J" + std::to_string(id) + R"J(,"method":"Runtime.evaluate","params":{"expression":"(function () {\n)J" + code + R"J(\n})()"}})J");
    const std::string r = find("\"id\":" + std::to_string(id++));
    const size_t at = r.find(":2:");
    return at == std::string::npos ? -1 : std::atoi(r.c_str() + at + 3);
  };
  EXPECT_EQ(column("return   none.x;"), 1);
  EXPECT_EQ(column("return   1 + none;"), 14);
  EXPECT_EQ(column("  if (!none) ;"), 3);
  EXPECT_EQ(column("while (none.x) ;"), 13);
  EXPECT_EQ(column("(() => none.x + 1)()"), 15);
  EXPECT_EQ(column("(() => none ? 1 : 2)()"), 8);
  EXPECT_EQ(column("(() => none && 1)()"), 13);
  EXPECT_EQ(column("var f = () => ({}); f().a.b"), 26);
}

// The program stops when its memory is used up, before it has used up what it gets for the pause: soon, also when its turns are large and few,
// and when nothing but a native function runs for long.
TEST_F(CDPWaitTest, TheProgramStopsWhenItsMemoryIsUsedUp) {
  run("function big() {\n  const b = new Uint8Array(1 << 20).fill(1);\n  return b;\n}\nfunction f() { return 1 }\n0", "big.js");
  const auto limit = [&] {
    JSMemoryUsage use;
    JS_RunGC(rt_);
    JS_ComputeMemoryUsage(rt_, &use);
    JS_SetMemoryLimit(rt_, (size_t)use.malloc_size + (30 << 20));
  };
  // it goes on with what the pause has given it, and then there is an exception as always
  const auto fill = [&](const char *name) {
    return run("var all = [], n = 0; try { for (; n < 1000; n++) all.push(big()); } catch { all = [] } n", name);
  };
  limit();
  int turns = fill("loop.js");
  EXPECT_GE(turns, 40);
  EXPECT_LT(turns, 1000);
  EXPECT_EQ(pauses(), 1);
  EXPECT_NE(find("Debugger.paused").find("\"reason\":\"OOM\""), std::string::npos) << find("Debugger.paused");
  // at the statement after the call that took the memory
  EXPECT_NE(find("Debugger.paused").find("\"functionName\":\"big\""), std::string::npos) << find("Debugger.paused");
  // it has freed that, and the limit is what it was
  JS_RunGC(rt_);
  run("for (let i = 0; i < 100000; i++) f(); 0", "free.js");
  EXPECT_GE(fill("again.js"), 40);
  EXPECT_EQ(pauses(), 2);
  // code in a black box stops, too
  send(R"J({"id":60,"method":"Debugger.setBlackboxPatterns","params":{"patterns":["boxed","big"]}})J");
  limit();
  sent_.clear();
  EXPECT_GE(fill("boxed.js"), 40);
  EXPECT_EQ(pauses(), 1);
  JS_SetMemoryLimit(rt_, 0);
}

// What WebAssembly makes when it is first asked for, the buffer of a memory and the object of a function, is as old as the memory and the instance.
TEST_F(CDPTest, AnEvaluationWithoutSideEffectsDoesNotWriteToWebAssembly) {
  if (run("typeof WebAssembly === 'object' ? 1 : 0", "has.js") != 1) return;
  // a table "t" with one function that is not exported
  run("var memory = new WebAssembly.Memory({initial: 1});\n"
      "var table = new WebAssembly.Instance(new WebAssembly.Module(new Uint8Array([0,97,115,109,1,0,0,0, 1,4,1,96,0,0, 3,2,1,0,"
      " 4,4,1,112,0,1, 7,5,1,1,116,1,0, 9,7,1,0,65,0,11,1,0, 10,4,1,2,0,11]))).exports.t; 1", "module.js");
  const auto quiet = [&](const std::string &text) {
    sent_.clear();
    send(R"J({"id":50,"method":"Runtime.evaluate","params":{"throwOnSideEffect":true,"expression":")J" + text + R"J("}})J");
    return find(R"J("id":50)J").find("side-effect") == std::string::npos;
  };
  EXPECT_FALSE(quiet("new Uint8Array(memory.buffer)[0] = 66"));
  EXPECT_EQ(run("new Uint8Array(memory.buffer)[0]", "look.js"), 0);
  EXPECT_FALSE(quiet("table.get(0).mark = 5"));
  EXPECT_EQ(run("table.get(0).mark === undefined ? 1 : 0", "look.js"), 1);
  EXPECT_TRUE(quiet("new Uint8Array(new WebAssembly.Memory({initial: 1}).buffer)[0] = 66"));
  EXPECT_TRUE(quiet("memory.buffer.byteLength"));
}

// Of what the native functions do, only what the program could see is refused.
TEST_F(CDPTest, AnEvaluationWithoutSideEffectsRunsWhatChangesNothing) {
  run("var bytes = new Uint8Array(3), all = /[0-9]/g; 0", "old.js");
  const auto quiet = [&](const std::string &text) {
    sent_.clear();
    send(R"J({"id":50,"method":"Runtime.evaluate","params":{"throwOnSideEffect":true,"expression":")J" + text + R"J("}})J");
    return find(R"J("id":50)J").find("side-effect") == std::string::npos;
  };
  EXPECT_TRUE(quiet("Reflect.isExtensible(bytes)"));
  EXPECT_TRUE(quiet("bytes.filter(() => true)"));
  EXPECT_FALSE(quiet("bytes.set([1])"));
  EXPECT_TRUE(quiet("new AsyncDisposableStack().disposeAsync(); 1"));
  for (const char *text : {"'1234'.match(all)", "'1234'.replace(all, 'e')", "'1234'.replaceAll(all, 'e')"}) {
    run("all.lastIndex = 2; 0", "set.js");
    EXPECT_FALSE(quiet(text)) << text;
    EXPECT_EQ(run("all.lastIndex", "look.js"), 2) << text;
  }
  EXPECT_TRUE(quiet("'1234'.match(/[0-9]/g)"));
}

// The `prototype` of a function is made when it is first asked for, here where objects of the evaluation were before: it is not one of them.
TEST_F(CDPTest, AnEvaluationWithoutSideEffectsDoesNotWriteToAPrototypeMadeInIt) {
  run("var old = []; for (let i = 0; i < 500; i++) old.push((0, eval)('(function () {})')); 1", "old.js");
  send(R"J({"id":50,"method":"Runtime.evaluate","params":{"throwOnSideEffect":true,"expression":"(() => { for (let i = 0; i < 5000; i++) { const o = {}; o.a = i; }for (const f of old) try { f.prototype.mark = 1; } catch {} })()"}})J");
  EXPECT_EQ(run("old.filter(f => f.prototype.mark).length", "look.js"), 0);
}

#ifdef QJS_HAVE_INTL
// Intl is written in JavaScript, with caches of its own. Its functions may be called, but what they are given may change nothing, and neither may what
// has taken the place of one of them.
TEST_F(CDPTest, AnEvaluationWithoutSideEffectsMayUseIntl) {
#ifdef QJS_INTL_DESKTOP_PLATFORM
  qjs_intl_install_desktop_platform();
#endif
  qjs_intl_install(ctx_);
  const auto quiet = [&](const std::string &text) {
    sent_.clear();
    send(R"J({"id":50,"method":"Runtime.evaluate","params":{"throwOnSideEffect":true,"expression":")J" + text + R"J("}})J");
    const std::string all = find(R"J("id":50)J");
    return all.find("side-effect") != std::string::npos ? "effect" : all.find("exceptionDetails") != std::string::npos ? "error " + all : "ok";
  };
  // before the program has used Intl, and what is made for it stays
  EXPECT_EQ(quiet("(5).toLocaleString('en')"), "ok");
  EXPECT_EQ(quiet("typeof Intl"), "ok");
  EXPECT_EQ(quiet("Intl.mark = 1"), "effect");
  EXPECT_EQ(quiet("Intl.NumberFormat.mark = 1"), "effect");
  EXPECT_EQ(run("Intl.mark === undefined && Intl.NumberFormat.mark === undefined ? 1 : 0", "look.js"), 1);
  run("var nf = new Intl.NumberFormat('en'), col = new Intl.Collator('en'), dtf = new Intl.DateTimeFormat('en'), list = [], seen = new Set([1, 2]),\n"
      "seg = new Intl.Segmenter('en').segment('a b')[Symbol.iterator](), lf = new Intl.ListFormat('en'), words = new Set(['a', 'b']).values(); 1", "make.js");
  for (const char *text :
       {"nf.format(1234.5)", "nf.formatToParts(1)", "nf.resolvedOptions()", "col.compare('a', 'b')", "dtf.format(new Date(5))", "dtf.format(5)",
        "new Intl.PluralRules('en').select(2)", "new Intl.Locale('en-US').maximize().toString()", "new Intl.Locale('en-US').region",
        "Intl.getCanonicalLocales('EN-us')[0]", "Intl.DateTimeFormat.supportedLocalesOf(['en'])", "lf.format(['a', 'b'])", "'a'.localeCompare('b')",
        "'a'.toLocaleUpperCase('tr')", "[1, 2].toLocaleString('de')", "new Date(5).toLocaleDateString('en')", "[...new Intl.Segmenter('en').segment('a b')].length",
        "new Intl.NumberFormat('en', {get style() { return 'percent' }}).format(1)"})
    EXPECT_EQ(quiet(text), "ok") << text;
#if QJS_REGVM
  // the stack VM refuses every write to an object
  EXPECT_EQ(quiet("new Intl.NumberFormat('en').format.x = 1"), "ok");
#endif
  for (const char *text :
       {"nf.format.x = 1", "col.compare.x = 1", "dtf.format.x = 1", "seg.next()", "Intl.getCanonicalLocales = null",
        "new Intl.NumberFormat('en', {get style() { list.push(1); return 'percent' }})", "nf.format({valueOf() { list.push(1); return 1 }})",
        "new Intl.NumberFormat({toString: list.push.bind(list), length: 1, 0: 'en'}, {style: {toString: list.push.bind(list)}})",
        "[{__proto__: list, toLocaleString: list.push.bind(list)}].toLocaleString()", "lf.format(words)",
        "[Object.assign([], {toLocaleString: seen.clear.bind(seen)})].toLocaleString()"})
    EXPECT_EQ(quiet(text), "effect") << text;
  EXPECT_EQ(run("list.length", "look.js"), 0);
  EXPECT_EQ(run("[...words].length + seen.size", "look.js"), 4);
  EXPECT_EQ(run("seg.next().value.index", "look.js"), 0);
  // an element with a native method of its own that changes the element
  run("var held = [7]; held.toLocaleString = Array.prototype.pop; 1", "make.js");
  EXPECT_EQ(quiet("[held].toLocaleString()"), "effect");
  EXPECT_EQ(run("held.length", "look.js"), 1);
  // a method that was replaced is the program's own function, also with the text or the name of the one before
  run("var count = 0; const format = Intl.NumberFormat.prototype.formatToParts;\n"
      "Intl.NumberFormat.prototype.formatToParts = function formatToParts(x) { count++; return format.call(this, x); }; 1", "replace.js");
  EXPECT_EQ(quiet("nf.formatToParts(1)"), "effect");
  EXPECT_EQ(run("count", "look.js"), 0);
  run("Intl.Collator.prototype.resolvedOptions = Array.prototype.push.bind(list); 1", "replace.js");
  EXPECT_EQ(quiet("col.resolvedOptions(1)"), "effect");
  EXPECT_EQ(run("list.length", "look.js"), 0);
  // the parts of the layer that are not for the program
  EXPECT_EQ(quiet("Intl.__qjsPerf.reset()"), "effect");
  EXPECT_EQ(quiet("[1].forEach(Intl.__qjsPerf.reset, Intl.__qjsPerf)"), "effect");
}
#endif

// A client may run a script for the commands of the console. A pause that was asked for before is for the expression.
TEST_F(CDPTest, APauseIsNotSpentOnTheCommandsOfTheConsole) {
  qjs_cdp_free(agent_);
  static QJSCDPSession *session;
  const auto dispatch = [](const std::string &m) { qjs_cdp_dispatch(session, m.c_str(), m.size()); };
  QJSCDPClient client = {};
  client.opaque = this;
  client.send = &CDPTest::collect;
  client.command_line_api = [](void *, JSContext *ctx, JSValueConst) {
    const char code[] = "globalThis.commands = 1;";
    JS_FreeValue(ctx, JS_Eval(ctx, code, sizeof(code) - 1, "commands.js", JS_EVAL_TYPE_GLOBAL));
  };
  agent_ = qjs_cdp_new_agent(rt_, &client);
  QJSCDPContextInfo info = {};
  info.group = 1;
  qjs_cdp_context_created(agent_, ctx_, &info);
  qjs_cdp_set_wait_hook(agent_, [](void *, bool paused) {
    const char go[] = R"J({"id":99,"method":"Debugger.resume"})J";
    if (paused) qjs_cdp_dispatch(session, go, sizeof(go) - 1);
  }, nullptr);
  session = qjs_cdp_connect(agent_, 1, this, nullptr, true);
  dispatch(R"J({"id":48,"method":"Debugger.enable"})J");
  dispatch(R"J({"id":49,"method":"Debugger.pause"})J");
  dispatch(R"J({"id":50,"method":"Runtime.evaluate","params":{"includeCommandLineAPI":true,"expression":"commands + 1\n//# sourceURL=typed.js"}})J");
  int pauses = 0;
  for (const auto &m : sent_) pauses += m.find("Debugger.paused") != std::string::npos;
  EXPECT_EQ(pauses, 1);
  // the commands are script 1
  EXPECT_NE(find("typed.js").find(R"J("scriptId":"2")J"), std::string::npos) << find("typed.js");
  EXPECT_NE(find("Debugger.paused").find(R"J("location":{"scriptId":"2")J"), std::string::npos) << find("Debugger.paused");
  EXPECT_NE(find(R"J("id":50)J").find("\"value\":2"), std::string::npos) << find(R"J("id":50)J");
  qjs_cdp_disconnect(session);
}

#if QJS_EMBED
// A page may forbid eval(); who types into the console is not the page, unless the frontend says so.
TEST_F(CDPTest, AnEvaluationMayUseEvalWhereTheHostRefusesIt) {
  JS_SetCodegenHook(rt_, [](JSContext *, JSValueConst, bool, JSValue *, void *) { return 0; }, nullptr);
  const auto evaluate = [&](const std::string &more) {
    sent_.clear();
    send(R"J({"id":50,"method":"Runtime.evaluate","params":{)J" + more + R"J("expression":"eval('20 + 1') * new Function('return 2')()"}})J");
    return find(R"J("id":50)J");
  };
  EXPECT_NE(evaluate("").find("\"value\":42"), std::string::npos);
  EXPECT_NE(evaluate(R"J("allowUnsafeEvalBlockedByCSP":true,)J").find("\"value\":42"), std::string::npos);
  EXPECT_NE(evaluate(R"J("allowUnsafeEvalBlockedByCSP":false,)J").find("EvalError"), std::string::npos);
  EXPECT_EQ(run("try { eval('1') } catch (e) { e instanceof EvalError ? 7 : 8 }", "page.js"), 7);
}
#endif

// The variables that a function does not use are gone when its maker has returned, and a scope without any is none.
TEST_F(CDPWaitTest, AFunctionListsOnlyTheVariablesItHolds) {
  run("function make() { let held = 1, lost = 2; { let gone = 3; return function f() { return held; }; } }\n"
      "class Secret { #p = 1; m() { return this.#p; } } var f = make(); 1", "scopes.js");
  auto scopes = [&](const std::string &expression) {
    sent_.clear();
    send(R"J({"id":50,"method":"Runtime.evaluate","params":{"expression":")J" + expression + "\"}}");
    send(R"J({"id":51,"method":"Runtime.getProperties","params":{"objectId":")J" + objectId(find(R"J("id":50)J")) + "\"}}");
    const std::string all = find(R"J("id":51)J");
    const size_t at = all.find("[[Scopes]]");
    sent_.clear();
    if (at == std::string::npos) return std::string();
    send(R"J({"id":52,"method":"Runtime.getProperties","params":{"ownProperties":true,"generatePreview":true,"objectId":")J" +
         objectId(all.substr(at)) + "\"}}");
    return find(R"J("id":52)J");
  };
  const std::string of_f = scopes("f"), of_class = scopes("Secret");
  EXPECT_NE(of_f.find("Closure (make)"), std::string::npos) << of_f;
  EXPECT_NE(of_f.find("\"held\""), std::string::npos) << of_f;
  EXPECT_EQ(of_f.find("\"lost\""), std::string::npos) << of_f;
  EXPECT_EQ(of_f.find("Block"), std::string::npos) << of_f;
  EXPECT_NE(of_class.find("Global"), std::string::npos) << of_class;
  EXPECT_EQ(of_class.find("Block"), std::string::npos) << of_class;
}

static std::string evaluate_command(int id, const std::string &frame, const std::string &text, const std::string &more = "") {
  return R"J({"id":)J" + std::to_string(id) + R"J(,"method":"Debugger.evaluateOnCallFrame","params":{"callFrameId":")J" + frame +
         R"J(","returnByValue":true,)J" + more + R"J("expression":")J" + text + "\"}}";
}

// The `this` of a frame is what an evaluation finds there. An arrow function that does not use the one of the function around it has not kept it.
TEST_F(CDPWaitTest, AnArrowFunctionHasTheThisAroundIt) {
  answers_ = {evaluate_command(5, "0", "this === globalThis"), evaluate_command(6, "1", "this === globalThis")};
  run("(() => { debugger; })(); 1", "top.js");
  EXPECT_NE(find("Debugger.paused").find(R"J("this":{"type":"object","className":"global")J"), std::string::npos) << find("Debugger.paused");
  EXPECT_NE(find(R"J("id":5)J").find(R"J("value":true)J"), std::string::npos) << find(R"J("id":5)J");
  EXPECT_NE(find(R"J("id":6)J").find(R"J("value":true)J"), std::string::npos) << find(R"J("id":6)J");
  sent_.clear();
  answers_ = {evaluate_command(7, "0", "typeof this"), evaluate_command(8, "1", "this.x")};
  run("(function f() { (() => { debugger; })(); }).call({x: 3}); 1", "inner.js");
  EXPECT_NE(find("Debugger.paused").find(R"J("this":{"type":"undefined"})J"), std::string::npos) << find("Debugger.paused");
  EXPECT_NE(find(R"J("id":7)J").find(R"J("value":"undefined")J"), std::string::npos) << find(R"J("id":7)J");
  EXPECT_NE(find(R"J("id":8)J").find(R"J("value":3)J"), std::string::npos) << find(R"J("id":8)J");
}

TEST_F(CDPWaitTest, AnEvaluationDoesNotMakeUpNewTarget) {
  answers_ = {evaluate_command(5, "0", "new.target"), evaluate_command(6, "0", "typeof new.target")};
  run("new (function C() { debugger; }); 1", "none.js");
  EXPECT_NE(find(R"J("id":5)J").find("new.target is not defined"), std::string::npos) << find(R"J("id":5)J");
  sent_.clear();
  answers_ = {evaluate_command(7, "0", "new.target.name")};
  run("new (function C() { new.target; debugger; }); 1", "some.js");
  EXPECT_NE(find(R"J("id":7)J").find(R"J("value":"C")J"), std::string::npos) << find(R"J("id":7)J");
}

// A function in code of eval reaches the variables of that code, those it declared around itself, and the object of a `with`.
TEST_F(CDPWaitTest, AFunctionInCodeOfEvalReachesWhatIsAroundIt) {
  answers_ = {evaluate_command(5, "0", "[own, made, prop, kept, late].join()"), evaluate_command(6, "0", "kept", R"J("scopeNumber":1,)J")};
  run("function f(kept) { with ({prop: 3, kept: 4}) { eval('let own = 1; var made = 2, late = 5; (function g() { debugger; })()'); } }\n"
      "f(9); 1", "eval.js");
  EXPECT_NE(find(R"J("id":5)J").find(R"J("value":"1,2,3,4,5")J"), std::string::npos) << find(R"J("id":5)J");
  EXPECT_NE(find(R"J("id":6)J").find(R"J("value":4)J"), std::string::npos) << find(R"J("id":6)J");
}

// Code of eval that declares nothing has no scope of its own in the list: number 1 is the function around the block.
TEST_F(CDPWaitTest, AScopeNumberCountsTheScopesThatAreShown) {
  answers_ = {evaluate_command(5, "0", "inner", R"J("scopeNumber":0,)J"), evaluate_command(6, "0", "inner", R"J("scopeNumber":1,)J"),
              evaluate_command(7, "0", "outer", R"J("scopeNumber":1,)J")};
  run("function f() { let outer = 1; { let inner = 2; eval('debugger;'); } }\nf(); 1", "number.js");
  EXPECT_NE(find(R"J("id":5)J").find(R"J("value":2)J"), std::string::npos) << find(R"J("id":5)J");
  EXPECT_NE(find(R"J("id":6)J").find("inner is not defined"), std::string::npos) << find(R"J("id":6)J");
  EXPECT_NE(find(R"J("id":7)J").find(R"J("value":1)J"), std::string::npos) << find(R"J("id":7)J");
}

// The object of a `with` is the program's own, no scope to set a variable in.
TEST_F(CDPWaitTest, AVariableIsNotSetInTheObjectOfAWith) {
  answers_ = {R"J({"id":5,"method":"Debugger.setVariableValue","params":{"callFrameId":"0","scopeNumber":0,"variableName":"a","newValue":{"value":4}}})J",
              R"J({"id":6,"method":"Debugger.setVariableValue","params":{"callFrameId":"0","scopeNumber":1,"variableName":"b","newValue":{"value":5}}})J"};
  EXPECT_EQ(run("(function (o) { var b = 2; with (o) { debugger; } return o.a * 10 + b; })({a: 1})", "with.js"), 15);
  EXPECT_NE(find(R"J("id":5)J").find("error"), std::string::npos) << find(R"J("id":5)J");
  EXPECT_EQ(find(R"J("id":6)J").find("error"), std::string::npos) << find(R"J("id":6)J");
}

TEST_F(CDPWaitTest, AnEvaluationInAModuleHasItsImportMeta) {
  answers_ = {evaluate_command(5, "0", "let f = () => import.meta; f() === import.meta && import.meta === globalThis.meta"),
              evaluate_command(6, "0", "eval('import.meta')")};
  JSValue v = JS_Eval(ctx_, "globalThis.meta = import.meta; debugger;", 40, "meta.mjs", JS_EVAL_TYPE_MODULE);
  EXPECT_FALSE(JS_IsException(v));
  JS_FreeValue(ctx_, v);
  EXPECT_NE(find(R"J("id":5)J").find(R"J("value":true)J"), std::string::npos) << find(R"J("id":5)J");
  EXPECT_NE(find(R"J("id":6)J").find("SyntaxError"), std::string::npos) << find(R"J("id":6)J");
  sent_.clear();
  answers_ = {evaluate_command(7, "0", "import.meta")};
  run("debugger; 1", "script.js");
  EXPECT_NE(find(R"J("id":7)J").find("SyntaxError"), std::string::npos) << find(R"J("id":7)J");
}

// The preview while one types reads console.memory. What the command line does is refused, and so is a look at the function that does it.
TEST_F(CDPWaitTest, AnEvaluationWithoutSideEffectsReadsOnlyWhatChangesNothing) {
  ASSERT_TRUE(qjs_cdp_add_console(agent_, ctx_));
  run("function f() {} 0", "f.js");
  int id = 100;
  auto refused = [&](const std::string &text) {
    sent_.clear();
    send(R"J({"id":)J" + std::to_string(++id) + R"J(,"method":"Runtime.evaluate","params":{"throwOnSideEffect":true,"includeCommandLineAPI":true,"expression":")J" +
         text + "\"}}");
    const std::string answer = find("\"id\":" + std::to_string(id));
    EXPECT_NE(answer.find("\"result\""), std::string::npos) << answer;
    return answer.find("Possible side-effect") != std::string::npos;
  };
  for (const char *text : {"typeof console.memory", "keys(f)", "typeof dir", "x => debug"}) EXPECT_FALSE(refused(text)) << text;
  for (const char *text :
       {"debug", "typeof copy", "debug.toString()", "debug(f)", "[f].forEach(debug)", "Reflect.apply(debug, null, [f])", "copy(1)",
        "JSON.stringify({toJSON: copy})", "debug = 1", "console.memory = 1", "queryObjects(Array)", "monitor(f)", "undebug(f)"})
    EXPECT_TRUE(refused(text)) << text;
  EXPECT_EQ(run("f(); 1", "call.js"), 1);
  EXPECT_EQ(pauses(), 0);
}

// The program is ended in a getter that the agent asked, for the report of a rejected promise: what rejected it ends too, at its next statement.
TEST_F(CDPWaitTest, AnEndInsideOfTheAgentEndsTheProgram) {
  JS_SetHostPromiseRejectionTracker(rt_, [](JSContext *ctx, JSValueConst, JSValueConst reason, bool handled, void *agent) {
    if (!handled) qjs_cdp_exception_thrown(static_cast<QJSCDPAgent *>(agent), ctx, reason, false);
  }, agent_);
  QJSCDPSession *s = qjs_cdp_connect(agent_, 0, this, nullptr, true);
  ASSERT_NE(s, nullptr);
  static const char enable[] = R"J({"id":4,"method":"Runtime.enable"})J";
  qjs_cdp_dispatch(s, enable, sizeof(enable) - 1);
  answers_ = {R"J({"id":5,"method":"Runtime.terminateExecution"})J", R"J({"id":6,"method":"Debugger.resume"})J"};
  static const char source[] = "var after = 1, once = true; const e = new Error('b');\n"
                               "Object.setPrototypeOf(e, {get name() { if (once) { once = false; debugger; for (;;) {} } return 'E'; }});\n[e, e].map(Promise.reject, Promise);\nafter = 2;";
  JSValue v = JS_Eval(ctx_, source, sizeof(source) - 1, "end.js", JS_EVAL_TYPE_GLOBAL);
  EXPECT_EQ(pauses(), 1);
  EXPECT_EQ(count("Runtime.exceptionThrown"), 1); /* the second one is rejected after the end */
  EXPECT_TRUE(JS_IsException(v));
  JS_FreeValue(ctx_, v);
  JS_FreeValue(ctx_, JS_GetException(ctx_));
  EXPECT_EQ(run("after", "after.js"), 1);
  EXPECT_EQ(run("after = 3; after", "next.js"), 3);
  JS_SetHostPromiseRejectionTracker(rt_, nullptr, nullptr);
  qjs_cdp_disconnect(s);
}

TEST_F(CDPWaitTest, TheScopeOfAModuleIsAllOfIt) {
  static const char source[] = "export let m = 1;\ndebugger;\nm;";
  JSValue v = JS_Eval(ctx_, source, sizeof(source) - 1, "whole.mjs", JS_EVAL_TYPE_MODULE);
  EXPECT_FALSE(JS_IsException(v));
  JS_FreeValue(ctx_, v);
  const std::string paused = find("Debugger.paused");
  EXPECT_NE(paused.find(R"J("type":"module")J"), std::string::npos) << paused;
  EXPECT_NE(paused.find(R"J("lineNumber":2,"columnNumber":2})J"), std::string::npos) << paused;
}

TEST_F(CDPWaitTest, AnIteratorOfACollectionHasTheNameOfItsClass) {
  const std::string head = R"J(,"method":"Debugger.evaluateOnCallFrame","params":{"callFrameId":"0","expression":")J";
  answers_ = {R"J({"id":5)J" + head + "new Map([[1, 2]]).entries()\"}}", R"J({"id":6)J" + head + "new Set([1]).values()\"}}",
              R"J({"id":7)J" + head + "({[Symbol.toStringTag]: 'Map Iterator'})\"}}"};
  run("debugger; 1", "iterators.js");
  EXPECT_NE(find(R"J("id":5)J").find(R"J("className":"MapIterator")J"), std::string::npos) << find(R"J("id":5)J");
  EXPECT_NE(find(R"J("id":6)J").find(R"J("className":"SetIterator")J"), std::string::npos) << find(R"J("id":6)J");
  EXPECT_NE(find(R"J("id":7)J").find(R"J("className":"Map Iterator")J"), std::string::npos) << find(R"J("id":7)J");
}

// Two scripts of one file in the same line: a breakpoint is only in the one that has the place.
TEST_F(CDPWaitTest, ABreakpointIsOnlyInAScriptThatHasItsPlace) {
  run("var first = 1; 0", "two.html");
  run("var second = 'a text that makes this one longer', third = 3; 0", "two.html");
  send(R"J({"id":5,"method":"Debugger.setBreakpointByUrl","params":{"url":"two.html","lineNumber":0,"columnNumber":45}})J");
  const std::string answer = find(R"J("id":5)J");
  const size_t at = answer.find("scriptId");
  EXPECT_NE(at, std::string::npos) << answer;
  EXPECT_EQ(answer.find("scriptId", at + 1), std::string::npos) << answer;
}

#if QJS_EMBED
TEST_F(CDPTest, AMistakeInJSONHasItsPlaceInTheText) {
  QJSCDPSession *s = qjs_cdp_connect(agent_, 0, this, nullptr, true);
  ASSERT_NE(s, nullptr);
  auto place_of = [&](const std::string &text) {
    sent_.clear();
    const std::string message = R"J({"id":5,"method":"Runtime.evaluate","params":{"expression":")J" + text + "\"}}";
    qjs_cdp_dispatch(s, message.c_str(), message.size());
    const std::string answer = find(R"J("id":5)J");
    const size_t at = answer.find("\"lineNumber\"", answer.find("exceptionDetails"));
    return at == std::string::npos ? answer : answer.substr(at, answer.find(",\"scriptId\"", at) - at);
  };
  EXPECT_EQ(place_of("JSON.parse('//')"), R"J("lineNumber":0,"columnNumber":0)J");
  EXPECT_EQ(place_of("JSON.parse('{\\\\n \\\"a\\\": y}')"), R"J("lineNumber":1,"columnNumber":6)J");
  EXPECT_EQ(place_of("JSON.parse('[1,')"), R"J("lineNumber":0,"columnNumber":3)J");
  qjs_cdp_disconnect(s);
}
#endif

// The text about an exception has only what its properties hold, and nothing that a getter of the program returns.
TEST_F(CDPTest, TheTextOfAnExceptionHasNothingFromAGetter) {
  QJSCDPSession *s = qjs_cdp_connect(agent_, 0, this, nullptr, true);
  ASSERT_NE(s, nullptr);
  auto ask = [&](const std::string &message) {
    sent_.clear();
    qjs_cdp_dispatch(s, message.c_str(), message.size());
    return find(R"J("id":5)J");
  };
  auto text_of = [&](const std::string &body) {
    const std::string made = ask(R"J({"id":5,"method":"Runtime.evaluate","params":{"expression":"(() => { const e = new Error('b'); )J" + body + R"J( return e; })()"}})J");
    const std::string answer = ask(R"J({"id":5,"method":"Runtime.getExceptionDetails","params":{"errorObjectId":")J" + objectId(made) + "\"}}");
    const size_t at = answer.find("\"text\":\"");
    return at == std::string::npos ? answer : answer.substr(at + 8, answer.find('"', at + 8) - at - 8);
  };
  EXPECT_EQ(text_of(""), "Error: b");
  EXPECT_EQ(text_of("e.name = 'N';"), "N: b");
  EXPECT_EQ(text_of("e.message = '';"), "Error");
  EXPECT_EQ(text_of("e.name = 7;"), "b");
  EXPECT_EQ(text_of("Object.defineProperty(e, 'message', {get() { return 'g'; }});"), "Error");
  EXPECT_EQ(text_of("Object.setPrototypeOf(e, {get name() { return 'G'; }});"), "b");
  qjs_cdp_disconnect(s);
}

// What the program has let go of is not in use, also if it is not freed yet.
TEST_F(CDPTest, AnAllocationProfileHasOnlyWhatIsInUse) {
  EXPECT_TRUE(JS_StartAllocationProfile(ctx_, 1000, 0, 0));
  run("(() => { var a = []; for (var i = 0; i < 3000; i++) a[i % 100] = {i, b: new Array(100).fill(42)}; return 1; })()", "trash.js");
  size_t len = 0, size = 0;
  char *text = JS_GetAllocationProfile(ctx_, &len);
  ASSERT_NE(text, nullptr);
  for (const char *p = text; (p = strstr(p, "\"selfSize\":")) != nullptr;) size += strtoul(p += 11, nullptr, 10);
  JS_FreeInspectText(text);
  JS_StopAllocationProfile(ctx_);
  /* 3 MB went by; a value left on the stack can hold the last 100 KB */
  EXPECT_TRUE(size < 200000) << size;
}

TEST_F(CDPWaitTest, AStaticBlockIsOneFrame) {
  run("new class { static a = 1; static { debugger; } }; 7", "block.js");
  const std::string paused = find("Debugger.paused");
  const std::string name = R"J("functionName":"<static_initializer>")J";
  const size_t at = paused.find(name);
  ASSERT_NE(at, std::string::npos);
  EXPECT_EQ(paused.find(name, at + 1), std::string::npos);
}

// The step out of an async function ends where the one that awaits it goes on.
TEST_F(CDPWaitTest, AStepOutOfAnAsyncFunctionEndsInTheOneThatAwaitsIt) {
  answers_ = {R"J({"id":5,"method":"Debugger.stepOut"})J"};
  run("async function inner() { await 1;\n"
      "  debugger; }\n"
      "async function outer() { await inner();\n"
      "  return 2; }\n"
      "Promise.resolve().then(() => 1);\n"
      "outer(); 0", "steps.js");
  drain();
  EXPECT_EQ(pauses(), 2);
  EXPECT_NE(find(R"J("reason":"step")J").find(R"J("functionName":"outer")J"), std::string::npos);
}

// The place where an `await` or a `yield` begins to wait is that of the statement again: one pause for each time that the statement starts.
TEST_F(CDPWaitTest, ABreakpointAtAnAwaitStopsOnce) {
  send(R"J({"id":2,"method":"Debugger.setBreakpointByUrl","params":{"url":"await.js","lineNumber":1}})J");
  run("async function f() {\n  await 1 + await 2;\n}\nf(); 0", "await.js");
  drain();
  EXPECT_EQ(pauses(), 1);
}

TEST_F(CDPWaitTest, ABreakpointAtAYieldStopsOnce) {
  send(R"J({"id":2,"method":"Debugger.setBreakpointByUrl","params":{"url":"yield.js","lineNumber":1}})J");
  run("function* f() {\n  yield 1;\n}\nfor (const x of f()); 0", "yield.js");
  EXPECT_EQ(pauses(), 1);
}

TEST_F(CDPWaitTest, ABreakpointInAForAwaitStopsOnceForEachValue) {
  send(R"J({"id":2,"method":"Debugger.setBreakpointByUrl","params":{"url":"loop.js","lineNumber":1,"columnNumber":19}})J");
  run("async function f() {\n  for await (const x of [1, 2, 3]);\n}\nf(); 0", "loop.js");
  drain();
  EXPECT_EQ(pauses(), 3);
}

// The generator has never written the slot of `arguments`.
TEST_F(CDPWaitTest, AnEvaluationReadsTheArgumentsOfAResumedGenerator) {
  answers_ = {evaluate_command(5, "0", "arguments[0]")};
  run("function* g(x) { const a = x + arguments[0];\n"
      "  const b = yield a;\n"
      "  yield a + b + arguments[0];\n"
      "  debugger; }\n"
      "const o = g(4); o.next(); o.next(1); o.next(); 0", "generator.js");
  EXPECT_NE(find(R"J("id":5)J").find(R"J("value":4)J"), std::string::npos) << find(R"J("id":5)J");
}

// Both classes have a method, a getter and a field of the same names: the evaluated code has those of the class it is in.
TEST_F(CDPWaitTest, APrivateNameIsThatOfTheClassAroundIt) {
  const std::string members = "[this.#m(), this.#g, this.#f, this.#f = this.#f + '!', this.#f, #m in this].join()";
  run("class A { #f = 'af'; #m() { return 'am'; } get #g() { return 'ag'; } inA() { debugger; return [this.#m, this.#g, this.#f]; } }\n"
      "class B extends A { #f = 'bf'; #m() { return 'bm'; } get #g() { return 'bg'; } inB() { debugger; } arrow() { [1].forEach(() => { this; debugger; }); } }\n"
      "class C { static #f = 'cf'; static #m() { return 'cm'; } }\n"
      "class D extends C { static #f = 'df'; static #m() { return 'dm'; } static inD() { debugger; } }\n"
      "const b = new B; 0", "private.js");
  int id = 5;
  for (const char *call : {"b.inB()", "b.arrow()", "b.inA()", "D.inD()"}) {
    answers_ = {evaluate_command(id, "0", id == 8 ? "this.#m() + this.#f" : members)};
    run(std::string(call) + "; 0", ("call" + std::to_string(id++) + ".js").c_str());
  }
  EXPECT_NE(find(R"J("id":5)J").find("bm,bg,bf,bf!,bf!,true"), std::string::npos) << find(R"J("id":5)J");
  EXPECT_NE(find(R"J("id":6)J").find("bm,bg,bf!,bf!!,bf!!,true"), std::string::npos) << find(R"J("id":6)J");
  EXPECT_NE(find(R"J("id":7)J").find("am,ag,af,af!,af!,true"), std::string::npos) << find(R"J("id":7)J");
  EXPECT_NE(find(R"J("id":8)J").find("dmdf"), std::string::npos) << find(R"J("id":8)J");
}

TEST_F(CDPWaitTest, AStepInAnAsyncFunctionOutlivesAnotherPause) {
  answers_ = {R"J({"id":5,"method":"Debugger.stepOver"})J", R"J({"id":6,"method":"Debugger.stepOver"})J"};
  run("async function f() { debugger; await 1;\n"
      "  return 2; }\n"
      "f();\n"
      "debugger; 0", "steps.js");
  drain();
  EXPECT_EQ(pauses(), 4);  // debugger, the await, the other debugger, the return
}

TEST_F(CDPWaitTest, AStepOverALoopOfOneCallLeavesIt) {
  answers_ = {R"J({"id":5,"method":"Debugger.stepOver"})J", R"J({"id":6,"method":"Debugger.stepOver"})J"};
  run("var i = 0; function h() { return i++ < 3; }\n"
      "debugger;\n"
      "while (h());\n"
      "i = 9;", "turns.js");
  EXPECT_EQ(pauses(), 3);
  EXPECT_EQ(find(R"J("id":6)J").empty(), false);
  EXPECT_EQ(find(R"J("lineNumber":3,"columnNumber":0},"url)J").empty(), false);
}

// Its caller begins to wait next, which is no place to stop: the step ends where the caller goes on.
TEST_F(CDPWaitTest, AStepOutOfAnAsyncFunctionPassesTheAwaitOfItsCaller) {
  answers_ = {R"J({"id":5,"method":"Debugger.stepOut"})J"};
  run("async function f() { debugger; await 1; }\n"
      "async function g() {\n"
      "  await f();\n"
      "  return 7;\n"
      "}\n"
      "g(); 0", "out.js");
  drain();
  EXPECT_EQ(pauses(), 2);
  EXPECT_NE(find(R"J("reason":"step")J").find(R"J("lineNumber":3)J"), std::string::npos) << find(R"J("reason":"step")J");
}

TEST_F(CDPWaitTest, ADirectiveIsNoPlaceToStop) {
  answers_ = {R"J({"id":5,"method":"Debugger.stepOver"})J", R"J({"id":6,"method":"Debugger.stepInto"})J"};
  run("function f(a) {\n"
      "  'use strict';\n"
      "  return a + 1;\n"
      "}\n"
      "debugger;\n"
      "f(1);", "strict.js");
  EXPECT_EQ(pauses(), 3);
  EXPECT_FALSE(find(R"J("lineNumber":2,"columnNumber":2},"url)J").empty());
}

TEST_F(CDPWaitTest, AnErrorOfAnEvaluationListsEachFrameOnce) {
  answers_ = {evaluate_command(5, "0", "try { null.x } catch (e) { e.stack.split('    at inner').length + ' ' + e.stack.split('    at outer').length }"),
              evaluate_command(6, "1", "try { null.x } catch (e) { e.stack.split('    at inner').length + ' ' + e.stack.split('    at outer').length }")};
  run("function inner() { debugger; }\n"
      "function outer() { inner(); }\n"
      "outer();", "once.js");
  EXPECT_NE(find(R"J("id":5)J").find(R"J("value":"2 2")J"), std::string::npos) << find(R"J("id":5)J");
  EXPECT_NE(find(R"J("id":6)J").find(R"J("value":"2 2")J"), std::string::npos) << find(R"J("id":6)J");
}

// The exception passes code of the program's own when that catches it, also after an `await`, and not when it stays among the ignored functions.
TEST_F(CDPWaitTest, AnExceptionIsIgnoredOnlyIfItPassesNothingElse) {
  send(R"J({"id":2,"method":"Debugger.setBlackboxPatterns","params":{"patterns":["frame\\.js"]}})J");
  send(R"J({"id":3,"method":"Debugger.setPauseOnExceptions","params":{"state":"all"}})J");
  run("function fail() { throw new Error('x'); }\n"
      "function inside(f) { try { f(); } catch (e) {} }\n"
      "async function later() { await 1; fail(); }\n"
      "async function laterInside() { try { await later(); } catch (e) {} }", "frame.js");
  run("function own() { try { fail(); } catch (e) {} }\n"
      "async function ownLater() { try { await later(); } catch (e) {} }\n"
      "function through() { inside(() => fail()); }", "own.js");
  run("inside(fail)", "frame.js");
  EXPECT_EQ(pauses(), 0);
  run("own()", "own.js");
  EXPECT_EQ(pauses(), 1);
  run("through()", "own.js");
  EXPECT_EQ(pauses(), 2);
  run("laterInside(); 0", "frame.js");
  drain();
  EXPECT_EQ(pauses(), 2);
  run("ownLater(); 0", "own.js");
  drain();
  EXPECT_EQ(pauses(), 3);
  run("later().finally(() => {}).catch(inside); 0", "frame.js");
  drain();
  EXPECT_EQ(pauses(), 3);
  run("const mine = () => {}; 0", "own.js");
  run("later().finally(mine).catch(inside); 0", "frame.js");
  drain();
  EXPECT_EQ(pauses(), 4);
}

TEST_F(CDPWaitTest, ASuppressedErrorIsNoSecondException) {
  send(R"J({"id":3,"method":"Debugger.setPauseOnExceptions","params":{"state":"all"}})J");
  run("let got; try { using a = { [Symbol.dispose]() { throw new Error('two'); } }; throw new Error('one'); } catch (e) { got = e; }\n"
      "if (!(got instanceof SuppressedError)) throw 'wrong';", "using.js");
  EXPECT_EQ(pauses(), 2);
}

TEST_F(CDPWaitTest, AThrowInPromiseTryIsToldOnce) {
  send(R"J({"id":3,"method":"Debugger.setPauseOnExceptions","params":{"state":"all"}})J");
  run("Promise.try(() => { throw new Error('x'); }).catch(() => {}); 0", "try.js");
  drain();
  EXPECT_EQ(pauses(), 1);
}

// The step ends with a function that never goes on. When it is freed, others get its memory, and none of them is what the step waits for.
TEST_F(CDPWaitTest, AStepDoesNotTakeALaterFunctionForTheOneItWaitsFor) {
  answers_ = {R"J({"id":5,"method":"Debugger.stepOver"})J", R"J({"id":6,"method":"Debugger.stepOver"})J"};
  run("async function lost(stop) {\n"
      "  if (stop) debugger;\n"
      "  await new Promise(() => {});\n"
      "  return stop;\n"
      "}\n"
      "lost(true); 0", "lost.js");
  const int before = pauses();
  JS_RunGC(rt_);
  run("const all = []; for (let i = 0; i < 2000; i++) all.push(lost(false)); 0", "others.js");
  drain();
  EXPECT_EQ(before, 2);
  EXPECT_EQ(pauses(), before);
}

TEST_F(CDPWaitTest, ALoopWithoutAStatementHasAPlaceToStop) {
  send(R"J({"id":2,"method":"Debugger.setBreakpointByUrl","params":{"url":"empty.js","lineNumber":1}})J");
  run("function f() {\n  while (true) {}\n}\n0", "empty.js");
  const std::string r = find(R"J("resolvedBreakpoints")J");
  EXPECT_NE(r.find(R"J("lineNumber":1,"columnNumber":2)J"), std::string::npos) << r;
}

TEST_F(CDPWaitTest, AScriptBehindTheLineOfABreakpointDoesNotGetIt) {
  send(R"J({"id":2,"method":"Debugger.setBreakpointByUrl","params":{"url":"far.js","lineNumber":2}})J");
  JSEvalOptions opt = {JS_EVAL_OPTIONS_VERSION, JS_EVAL_TYPE_GLOBAL, "far.js", 16};
  JS_FreeValue(ctx_, JS_Eval2(ctx_, "var a = 1;", 10, &opt));
  EXPECT_EQ(pauses(), 0);
}

// The host shows such a script on its own, though it is a part of a page.
TEST_F(CDPWaitTest, PlacesInAScriptThatNamesItselfCountFromItsStart) {
  send(R"J({"id":2,"method":"Debugger.setBreakpointByUrl","params":{"url":"own.js","lineNumber":1}})J");
  const char text[] = "var a = 1;\nvar b = 2;\n//# sourceURL=own.js";
  JSEvalOptions opt = {JS_EVAL_OPTIONS_VERSION, JS_EVAL_TYPE_GLOBAL, "page.html", 43};
  JS_FreeValue(ctx_, JS_Eval2(ctx_, text, sizeof(text) - 1, &opt));
  EXPECT_EQ(pauses(), 1);
  EXPECT_NE(find("Debugger.paused").find(R"J("lineNumber":1,"columnNumber":8)J"), std::string::npos)
      << find("Debugger.paused");
}

TEST_F(CDPWaitTest, DebugOfABoundFunctionStopsInItsTarget) {
  send(R"J({"id":2,"method":"Runtime.evaluate","params":{"expression":"function f() { return 1; } var g = f.bind(null).bind(null); debug(g); f()","includeCommandLineAPI":true}})J");
  EXPECT_EQ(pauses(), 1);
}

TEST_F(CDPTest, AGroupThatIsResetForgetsItsObjects) {
  QJSCDPSession *s = qjs_cdp_connect(agent_, 0, this, nullptr, true);
  ASSERT_NE(s, nullptr);
  const char text[] = R"J({"id":9,"method":"Runtime.evaluate","params":{"expression":"({a: 1})"}})J";
  qjs_cdp_dispatch(s, text, sizeof(text) - 1);
  EXPECT_NE(objectId(find(R"J("id":9)J")), "");
  qjs_cdp_reset_group(agent_, 0);
}

// A place behind the last one of a function is that last one, not the next one in the script.
TEST_F(CDPWaitTest, ABreakpointAtTheEndOfAFunctionStaysInIt) {
  send(R"J({"id":2,"method":"Debugger.setBreakpointByUrl","params":{"url":"end.js","lineNumber":2}})J");
  run("function f(x) {\n  return x + 1;\n}\nvar a = 1;\nf(a)", "end.js");
  EXPECT_EQ(pauses(), 1);
  EXPECT_NE(find("Debugger.paused").find(R"J("lineNumber":1,"columnNumber":15)J"), std::string::npos)
      << find("Debugger.paused");
}

// What the agent cannot do is refused, so that a frontend does not show it as done.
TEST_F(CDPWaitTest, WhatIsNotSupportedIsRefused) {
  const char *const refused[] = {
      R"J("method":"Debugger.setPauseOnExceptions","params":{"state":"some"})J",
      R"J("method":"Debugger.setBlackboxPatterns","params":{"patterns":["("]})J",
      R"J("method":"Debugger.setBlackboxedRanges","params":{"scriptId":"77","positions":[]})J"};
  const char *const accepted[] = {
      R"J("method":"Debugger.setPauseOnExceptions","params":{"state":"none"})J",
      R"J("method":"Debugger.setPauseOnExceptions","params":{"state":"caught"})J",
      R"J("method":"Debugger.setAsyncCallStackDepth","params":{"maxDepth":32})J",
      R"J("method":"Debugger.setAsyncCallStackDepth","params":{"maxDepth":0})J",
      R"J("method":"Debugger.setBlackboxPatterns","params":{"patterns":["x"]})J",
      R"J("method":"Debugger.setBlackboxPatterns","params":{"patterns":[]})J"};
  for (const char *m : refused) {
    sent_.clear();
    send(std::string(R"J({"id":8,)J") + m + "}");
    EXPECT_NE(find(R"J("id":8)J").find(R"J("error")J"), std::string::npos) << m;
  }
  for (const char *m : accepted) {
    sent_.clear();
    send(std::string(R"J({"id":8,)J") + m + "}");
    EXPECT_FALSE(find(R"J("id":8)J").empty()) << m;
    EXPECT_EQ(find(R"J("id":8)J").find(R"J("error")J"), std::string::npos) << m;
  }
}

TEST_F(CDPWaitTest, FreeingTheAgentInAPauseLetsTheProgramGoOn) {
  freeInPause_ = true;
  EXPECT_EQ(run("debugger; debugger; 8", "stop.js"), 8);
  EXPECT_EQ(waits_, 1);
  EXPECT_EQ(ends_, 0);
}

TEST_F(CDPWaitTest, FreeingTheAgentInItsOwnEvaluation) {
  const char *m =
      R"J({"id":6,"method":"Runtime.evaluate","params":{"expression":"freeAgent()"}})J";
  QJSCDPAgent *agent = agent_;
  qjs_cdp_send_message(agent, this, m, strlen(m));
  m = R"J({"id":7,"method":"Runtime.evaluate","params":{"expression":"1"}})J";
  qjs_cdp_send_message(agent, this, m, strlen(m));
  qjs_cdp_poll(agent);
  EXPECT_TRUE(agent_ == nullptr);
  EXPECT_TRUE(find(R"J("id":7)J").empty());
}

TEST_F(CDPWaitTest, FreeingTheAgentInAGetterOfAConsoleMessage) {
  JSValue v = JS_Eval(
      ctx_, "({ get a() { freeAgent(); return 1; } })", 40, "<o>",
      JS_EVAL_TYPE_GLOBAL);
  qjs_cdp_console_message(agent_, "log", &v, 1);
  JS_FreeValue(ctx_, v);
}

// The table of held objects grows while the properties of one of them are listed.
TEST_F(CDPTest, AnObjectWithManyObjectsInIt) {
  send(
      R"J({"id":1,"method":"Runtime.evaluate","params":{"expression":"var o = {}; for (var i = 0; i < 500; i++) o['k' + i] = {i}; o"}})J");
  const std::string evaluated = find(R"J("id":1)J");
  const size_t at = evaluated.find(R"J("objectId":")J");
  ASSERT_NE(at, std::string::npos);
  const std::string id =
      evaluated.substr(at + 12, evaluated.find('"', at + 12) - at - 12);
  send(
      R"J({"id":2,"method":"Runtime.getProperties","params":{"ownProperties":true,"objectId":")J" +
      id + R"J("}})J");
  EXPECT_NE(find(R"J("id":2)J").find(R"J("name":"k499")J"), std::string::npos);
}

bool has(const std::string &message, const char *part) {
  return message.find(part) != std::string::npos;
}

// --- the messages themselves ------------------------------------------------

TEST_F(CDPTest, StringsKeepWhatIsInThem) {
  std::string r = ask(
      R"J("method":"Runtime.evaluate","params":{"expression":"'a\\u0000b' + '\\\\ \\\"' + '\\n\\u0001' + '\ud83d\ude00\u00e9'"})J");
  EXPECT_TRUE(has(r, R"J("value":"a\u0000b\\ \"\u000a\u0001😀é")J")) << r;
  // half a pair is text too
  r = ask(
      R"J("method":"Runtime.evaluate","params":{"expression":"'\\ud83d'"})J");
  EXPECT_TRUE(has(r, R"J("value":"\ud83d")J")) << r;
  r = ask(
      R"J("method":"Runtime.evaluate","params":{"expression":"'\udc00'.charCodeAt(0)"})J");
  EXPECT_TRUE(has(r, R"J("value":56320)J")) << r;
}

TEST_F(CDPTest, NumbersKeepTheirValue) {
  EXPECT_TRUE(has(
      ask(R"J("method":"Runtime.evaluate","params":{"expression":"[1e300, 0.1, 5e-324][0]"})J"),
      R"J("value":1e+300)J"));
  EXPECT_TRUE(has(
      ask(R"J("method":"Runtime.evaluate","params":{"expression":"-0"})J"),
      R"J("unserializableValue":"-0")J"));
}

TEST_F(CDPTest, WhatIsNotJsonIsIgnored) {
  const std::string deep(100000, '[');
  const char *const bad[] = {
      "", "{", "[1,]", "{\"id\":1,}", "{\"id\" 1}", "\"\\u12\"", "\"\\", "nul",
      "{\"id\":1,\"method\":\"Runtime.evaluate\"} x", deep.c_str()};
  for (const char *m : bad) send(m);
  EXPECT_TRUE(sent_.empty());
}

// --- calling functions ------------------------------------------------------

TEST_F(CDPTest, CallFunctionOnUsesTheObjectAndTheArguments) {
  const std::string o = hold("({ v: 40 })"), p = hold("({ w: 2 })");
  std::string r = call(
      R"J("functionDeclaration":"function (a, b) { return this.v + a.w + b } // sum","objectId":")J" +
      o + R"J(","arguments":[{"objectId":")J" + p +
      R"J("},{"value":100}])J");
  EXPECT_TRUE(has(r, R"J("value":142)J")) << r;

  r = call(
      R"J("functionDeclaration":"(...a) => a.map((x) => typeof x + ':' + (Object.is(x, -0) ? '-0' : typeof x == 'object' ? JSON.stringify(x) : String(x))).join()","executionContextId":1,"arguments":[{"unserializableValue":"-0"},{"unserializableValue":"NaN"},{"unserializableValue":"-123n"},{},{"value":{"a":[1,"é"]}},{"value":null}])J");
  EXPECT_TRUE(has(
      r,
      R"J(number:-0,number:NaN,bigint:-123,undefined:undefined,object:{\"a\":[1,\"é\"]},object:null)J"))
      << r;
}

TEST_F(CDPTest, CallFunctionOnByValueAndInTheGroupOfItsObject) {
  const std::string o = hold("({ v: [1, { x: 'y' }] })");
  const std::string decl =
      R"J("functionDeclaration":"function () { return this.v }","objectId":")J" +
      o + "\"";
  std::string r = call(decl + R"J(,"returnByValue":true)J");
  EXPECT_TRUE(has(r, R"J("value":[1,{"x":"y"}])J")) << r;
  EXPECT_FALSE(has(r, "objectId"));

  const std::string result = objectId(call(decl));
  ASSERT_FALSE(result.empty());
  ask(R"J("method":"Runtime.releaseObjectGroup","params":{"objectGroup":"held"})J");
  r = ask(
      R"J("method":"Runtime.getProperties","params":{"objectId":")J" + result +
      "\"}");
  EXPECT_TRUE(has(r, R"J("error")J")) << r;
}

TEST_F(CDPTest, CallFunctionOnReportsWhatGoesWrong) {
  const std::string o = hold("({})");
  const std::string on = R"J(,"objectId":")J" + o + "\"";
  EXPECT_TRUE(has(call(R"J("executionContextId":1)J"), R"J("error")J"));
  EXPECT_TRUE(has(
      call(R"J("functionDeclaration":"function () {}")J"), R"J("error")J"));
  EXPECT_TRUE(has(
      call(R"J("functionDeclaration":"function () {}","executionContextId":7)J"),
      "-32000"));
  EXPECT_TRUE(has(
      call(R"J("functionDeclaration":"function () {}","objectId":"12345")J"),
      R"J("error")J"));
  EXPECT_TRUE(has(
      call(R"J("functionDeclaration":"1 + 1")J" + on),
      "does not evaluate to a function"));
  EXPECT_TRUE(has(
      call(
          R"J("functionDeclaration":"function () {}","arguments":[{"unserializableValue":"alert()n"}])J" +
          on),
      R"J("error")J"));
  std::string r = call(
      R"J("functionDeclaration":"function () { throw new TypeError('no') }")J" +
      on);
  EXPECT_TRUE(has(r, R"J("exceptionDetails")J") && has(r, "TypeError: no")) << r;
  r = call(R"J("functionDeclaration":"function ( {")J" + on);
  EXPECT_TRUE(has(r, "SyntaxError")) << r;
  // a cycle has no JSON
  r = call(
      R"J("functionDeclaration":"function () { this.me = this; return this }","returnByValue":true)J" +
      on);
  EXPECT_TRUE(has(r, R"J("error")J")) << r;
  // and none of it is left behind for the program
  EXPECT_EQ(run("5", "after.js"), 5);
}

TEST_F(CDPTest, CallFunctionOnWithAPromise) {
  const std::string end =
      R"J(,"executionContextId":1,"awaitPromise":true)J";
  // the embedder runs the jobs, and the answer comes with them
  auto answer = [&](const std::string &request) {
    EXPECT_TRUE(call(request).empty());
    drain();
    return find(R"J({"id":)J" + std::to_string(asked_) + ",");
  };
  EXPECT_TRUE(has(
      answer(R"J("functionDeclaration":"() => Promise.resolve(3)")J" + end),
      R"J("value":3)J"));
  EXPECT_TRUE(has(
      answer(R"J("functionDeclaration":"() => Promise.reject(4)")J" + end),
      R"J("exceptionDetails")J"));
}

// A promise that is not settled yet is answered when it is.
TEST_F(CDPTest, APromiseIsWaitedFor) {
  const std::string end =
      R"J(,"executionContextId":1,"awaitPromise":true)J";
  auto pending = [&](const std::string &request) {
    return ask(request).empty();
  };
  EXPECT_TRUE(pending(
      R"J("method":"Runtime.callFunctionOn","params":{"functionDeclaration":"() => new Promise((a, b) => { yes = a; no = b })")J" +
      end + "}"));
  const std::string first = R"J("id":)J" + std::to_string(asked_) + ",";
  EXPECT_EQ(run("yes(35); 1", "a.js"), 1);
  EXPECT_TRUE(find(first).empty());
  drain();
  EXPECT_TRUE(has(find(first), R"J("value":35)J"));

  EXPECT_TRUE(pending(
      R"J("method":"Runtime.evaluate","params":{"expression":"new Promise((a, b) => { no = b })","awaitPromise":true})J"));
  const std::string second = R"J("id":)J" + std::to_string(asked_) + ",";
  EXPECT_EQ(run("no(new Error('later')); 1", "a.js"), 1);
  drain();
  EXPECT_TRUE(has(find(second), R"J("exceptionDetails")J"));
  EXPECT_TRUE(has(find(second), "later"));

  // nobody can settle this one, and it is kept until its group is released
  ask(R"J("method":"Runtime.evaluate","params":{"expression":"new Promise(() => {})","awaitPromise":true,"objectGroup":"waits"})J");
  const std::string third = R"J("id":)J" + std::to_string(asked_) + ",";
  JS_RunGC(rt_);
  qjs_cdp_poll(agent_);
  EXPECT_TRUE(find(third).empty());
  ask(R"J("method":"Runtime.releaseObjectGroup","params":{"objectGroup":"waits"})J");
  JS_RunGC(rt_);
  JS_RunGC(rt_);
  qjs_cdp_poll(agent_);
  EXPECT_TRUE(has(find(third), "collected"));
}

// What is ended takes the jobs with it that it left behind, and nothing after it.
TEST_F(CDPWaitTest, EndingTheProgramDropsTheJobsThatWait) {
  answers_ = {R"J({"id":70,"method":"Runtime.terminateExecution"})J",
              R"J({"id":71,"method":"Debugger.resume"})J"};
  EXPECT_EQ(run("var ran = 0; Promise.resolve().then(() => { ran = 1 }); debugger; for (;;) {}", "ends.js"), -1);
  drain();
  EXPECT_TRUE(has(ask(R"J("method":"Runtime.evaluate","params":{"expression":"ran"})J"), R"J("value":0)J"));
}

// Ending what runs is over with it: what the program runs next is not ended.
#define END_AND_GO_ON \
  {R"J({"id":70,"method":"Runtime.terminateExecution"})J", R"J({"id":71,"method":"Debugger.resume"})J"}

TEST_F(CDPWaitTest, EndingAScriptSparesTheNextOnes) {
  answers_ = END_AND_GO_ON;
  EXPECT_EQ(run("debugger; for (;;) {}", "first.js"), -1);
  EXPECT_EQ(run("1 + 2", "second.js"), 3);
  EXPECT_EQ(run("1 + 3", "third.js"), 4);
}

TEST_F(CDPWaitTest, EndingACallSparesTheNextOnes) {
  run("function f() { debugger; for (;;) {} } function g(k) { let n = 0; for (let i = 0; i < k; i++) n += 1; return n }", "defs.js");
  JSValue global = JS_GetGlobalObject(ctx_);
  auto callIt = [&](const char *name, int k) {
    JSValue f = JS_GetPropertyStr(ctx_, global, name), a = JS_NewInt32(ctx_, k);
    JSValue v = JS_Call(ctx_, f, JS_UNDEFINED, 1, &a);
    int32_t n = -1;
    if (JS_IsException(v)) JS_FreeValue(ctx_, JS_GetException(ctx_));
    else JS_ToInt32(ctx_, &n, v);
    JS_FreeValue(ctx_, v);
    JS_FreeValue(ctx_, f);
    return n;
  };
  answers_ = END_AND_GO_ON;
  EXPECT_EQ(callIt("f", 0), -1);
  EXPECT_EQ(callIt("g", 3), 3);
  EXPECT_EQ(callIt("g", 200000), 200000);
  EXPECT_EQ(callIt("g", 5), 5);
  EXPECT_EQ(callIt("g", 200000), 200000);
  JS_FreeValue(ctx_, global);
}

TEST_F(CDPWaitTest, JobsOfTheNextRunAreKept) {
  answers_ = END_AND_GO_ON;
  EXPECT_EQ(run("var ran = 0; Promise.resolve().then(() => { ran = 1 }); debugger; for (;;) {}", "first.js"), -1);
  EXPECT_EQ(run("Promise.resolve().then(() => { ran += 10 }); 5", "second.js"), 5);
  drain();
  EXPECT_EQ(run("ran", "third.js"), 10);
}

// A native function that takes the exception does not keep the script around it alive.
TEST_F(CDPWaitTest, EndingReachesTheOutermostScript) {
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(ctx_, global, "swallow", JS_NewCFunction(ctx_, [](JSContext *ctx, JSValueConst, int, JSValueConst *argv) {
    JSValue v = JS_Call(ctx, argv[0], JS_UNDEFINED, 0, nullptr);
    if (JS_IsException(v)) JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, v);
    return JS_UNDEFINED;
  }, "swallow", 1));
  JS_FreeValue(ctx_, global);
  answers_ = END_AND_GO_ON;
  EXPECT_EQ(run("swallow(() => { debugger; for (;;) {} }); for (;;) {}", "first.js"), -1);
  EXPECT_EQ(run("let n = 0; for (let i = 0; i < 200000; i++) n += 1; n", "second.js"), 200000);
}

// The agent goes while a request waits, and the promise is settled afterwards.
TEST_F(CDPTest, FreeingTheAgentWhileARequestWaits) {
  ask(R"J("method":"Runtime.evaluate","params":{"expression":"new Promise((a) => { yes = a })","awaitPromise":true})J");
  freeAgent(ctx_, JS_UNDEFINED, 0, nullptr);
  const size_t before = sent_.size();
  EXPECT_EQ(run("yes(1); 1", "a.js"), 1);
  drain();
  EXPECT_EQ(sent_.size(), before);
}


// --- stacks across time -----------------------------------------------------

TEST_F(CDPWaitTest, APauseShowsWhereThePromiseCameFrom) {
  send(R"J({"id":3,"method":"Debugger.setAsyncCallStackDepth","params":{"maxDepth":4}})J");
  run("function asks() { return Promise.resolve(1).then(function late() { debugger }) }\n"
      "function outer() { asks() }\nouter();\n",
      "a.js");
  drain();
  const std::string m = find("Debugger.paused");
  const size_t at = m.find(R"J("asyncStackTrace")J");
  ASSERT_NE(at, std::string::npos) << m;
  const std::string rest = m.substr(at);
  EXPECT_TRUE(has(rest, R"J("description":"Promise.then")J")) << rest;
  EXPECT_TRUE(has(rest, R"J("functionName":"asks")J")) << rest;
  EXPECT_TRUE(has(rest, R"J("functionName":"outer")J")) << rest;
  EXPECT_FALSE(has(rest, R"J("functionName":"late")J")) << rest;
}

TEST_F(CDPWaitTest, APauseBehindAnAwaitShowsWhoWaited) {
  send(R"J({"id":3,"method":"Debugger.setAsyncCallStackDepth","params":{"maxDepth":4}})J");
  run("async function waits() { await null; debugger }\n"
      "function outer() { waits() }\nouter();\n",
      "a.js");
  drain();
  const std::string m = find("Debugger.paused");
  const size_t at = m.find(R"J("asyncStackTrace")J");
  ASSERT_NE(at, std::string::npos) << m;
  EXPECT_TRUE(has(m.substr(at), R"J("description":"await")J")) << m;
  EXPECT_TRUE(has(m.substr(at), R"J("functionName":"outer")J")) << m;
}

TEST_F(CDPWaitTest, ATaskOfTheEmbeddersShowsWhereItWasAskedFor) {
  static int task;
  send(R"J({"id":3,"method":"Debugger.setAsyncCallStackDepth","params":{"maxDepth":2}})J");
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(
      ctx_, global, "later",
      JS_NewCFunction(
          ctx_,
          [](JSContext *ctx, JSValue, int, JSValue *) {
            auto *self = static_cast<CDPTest *>(JS_GetContextOpaque(ctx));
            qjs_cdp_async_task_scheduled(
                agentOf(self), ctx, "setTimeout", &task, false);
            return JS_UNDEFINED;
          },
          "later", 0));
  JS_FreeValue(ctx_, global);
  run("function starts() { later() }\nstarts();\n", "a.js");
  qjs_cdp_async_task_started(agent_, &task);
  run("debugger;\n", "b.js");
  qjs_cdp_async_task_finished(agent_, &task);
  const std::string m = find("Debugger.paused");
  EXPECT_TRUE(has(m, R"J("description":"setTimeout")J")) << m;
  EXPECT_TRUE(has(m, R"J("functionName":"starts")J")) << m;
  sent_.clear();
  run("debugger;\n", "b.js");
  EXPECT_FALSE(has(find("Debugger.paused"), "asyncStackTrace"));
}

// Many promises: the oldest stacks make room, and nothing is left behind.
TEST_F(CDPWaitTest, ManyPromisesKeepTheirStacksInOrder) {
  send(R"J({"id":3,"method":"Debugger.setAsyncCallStackDepth","params":{"maxDepth":3}})J");
  EXPECT_EQ(
      run("var n = 0; async function f() { for (let i = 0; i < 9000; i++) "
          "await i; n = 1 } f(); 5",
          "a.js"),
      5);
  drain();
  EXPECT_EQ(run("n", "b.js"), 1);
  send(R"J({"id":4,"method":"Debugger.setAsyncCallStackDepth","params":{"maxDepth":0}})J");
  EXPECT_EQ(run("Promise.resolve().then(() => { n = 2 }); 6", "c.js"), 6);
  drain();
  EXPECT_EQ(run("n", "b.js"), 2);
}

// --- black boxes ------------------------------------------------------------

TEST_F(CDPWaitTest, NothingStopsInABlackBox) {
  static const char lib[] = "function lib(f) { debugger; return f() }\n";
  qjs_cdp_script_loaded(agent_, "http://x/lib.js", lib);
  run(lib, "http://x/lib.js");
  static const char app[] = "lib(function mine() { debugger; return 1 });\n";
  qjs_cdp_script_loaded(agent_, "http://x/app.js", app);
  send(R"J({"id":3,"method":"Debugger.setBlackboxPatterns","params":{"patterns":["/lib\\.js$"]}})J");
  run(app, "http://x/app.js");
  EXPECT_EQ(pauses(), 1);
  EXPECT_TRUE(has(find("Debugger.paused"), R"J("functionName":"mine")J"));

  sent_.clear();
  send(R"J({"id":4,"method":"Debugger.setBlackboxPatterns","params":{"patterns":[]}})J");
  run(app, "http://x/app.js");
  EXPECT_EQ(pauses(), 2);

  // a breakpoint that somebody set there stops all the same
  sent_.clear();
  send(R"J({"id":5,"method":"Debugger.setBlackboxPatterns","params":{"patterns":["lib"]}})J");
  send(R"J({"id":6,"method":"Debugger.setBreakpointByUrl","params":{"url":"http://x/lib.js","lineNumber":0}})J");
  run(app, "http://x/app.js");
  EXPECT_GE(pauses(), 2);
}

TEST_F(CDPWaitTest, PartOfAScriptIsABlackBox) {
  static const char text[] =
      "function a() { debugger }\nfunction b() { debugger }\n"
      "function c() { debugger }\na(); b(); c();\n";
  send(R"J({"id":3,"method":"Debugger.setSkipAllPauses","params":{"skip":true}})J");
  run(text, "parts.js");
  send(R"J({"id":4,"method":"Debugger.setSkipAllPauses","params":{"skip":false}})J");
  const std::string id = scriptId(find("scriptParsed"));
  const std::string set =
      R"J("method":"Debugger.setBlackboxedRanges","params":{"scriptId":")J" + id +
      R"J(","positions":)J";
  EXPECT_FALSE(has(
      ask(set +
          R"J([{"lineNumber":1,"columnNumber":0},{"lineNumber":2,"columnNumber":0}]})J"),
      R"J("error")J"));
  run("a(); b(); c();", "calls.js");
  EXPECT_EQ(pauses(), 2);
  for (const auto &m : sent_)
    EXPECT_FALSE(has(m, R"J("callFrameId":"0","functionName":"b")J")) << m;
  EXPECT_TRUE(has(
      ask(set +
          R"J([{"lineNumber":2,"columnNumber":0},{"lineNumber":1,"columnNumber":0}]})J"),
      "not sorted"));
}

TEST_F(CDPWaitTest, AnExceptionInABlackBoxDoesNotStop) {
  static const char lib[] = "function bad() { try { throw 1 } catch (e) { } }\n";
  qjs_cdp_script_loaded(agent_, "lib.js", lib);
  run(lib, "lib.js");
  send(R"J({"id":3,"method":"Debugger.setPauseOnExceptions","params":{"state":"all"}})J");
  run("bad();\n", "app.js");
  EXPECT_EQ(pauses(), 1);
  send(R"J({"id":4,"method":"Debugger.setBlackboxPatterns","params":{"patterns":["lib"]}})J");
  run("bad();\n", "app.js");
  EXPECT_EQ(pauses(), 1);
}

// --- stopping at exceptions -------------------------------------------------

TEST_F(CDPWaitTest, ExceptionsStopTheProgramWhenAskedFor) {
  const char *caught = "try { throw 1 } catch (e) { 1 }";
  const char *uncaught =
      "function f(secret) {\n  throw new Error('oh ' + secret)\n}\nf(5)";
  EXPECT_EQ(run(caught, "a.js"), 1);
  EXPECT_EQ(run(uncaught, "a.js"), -1);
  EXPECT_EQ(pauses(), 0);

  ask(R"J("method":"Debugger.setPauseOnExceptions","params":{"state":"uncaught"})J");
  EXPECT_EQ(run(caught, "a.js"), 1);
  EXPECT_EQ(pauses(), 0);
  answers_ = {
      R"J({"id":5,"method":"Debugger.evaluateOnCallFrame","params":{"callFrameId":"0","expression":"secret * 2"}})J"};
  EXPECT_EQ(run(uncaught, "a.js"), -1);
  EXPECT_EQ(pauses(), 1);
  const std::string m = find("Debugger.paused");
  EXPECT_TRUE(has(m, R"J("reason":"exception")J")) << m;
  EXPECT_TRUE(has(m, R"J("uncaught":true)J")) << m;
  EXPECT_TRUE(has(m, "Error: oh 5")) << m;
  EXPECT_TRUE(has(m, R"J("functionName":"f")J")) << m;
  EXPECT_TRUE(has(m, R"J("lineNumber":1)J")) << m;
  EXPECT_TRUE(has(find(R"J("id":5)J"), R"J("value":10)J"));

  ask(R"J("method":"Debugger.setPauseOnExceptions","params":{"state":"all"})J");
  sent_.clear();
  EXPECT_EQ(run(caught, "a.js"), 1);
  EXPECT_EQ(pauses(), 1);
  EXPECT_TRUE(has(find("Debugger.paused"), R"J("uncaught":false)J"));
  ask(R"J("method":"Debugger.setSkipAllPauses","params":{"skip":true})J");
  EXPECT_EQ(run(caught, "a.js"), 1);
  EXPECT_EQ(pauses(), 1);
  ask(R"J("method":"Debugger.setSkipAllPauses","params":{"skip":false})J");
  ask(R"J("method":"Debugger.setPauseOnExceptions","params":{"state":"none"})J");
  EXPECT_EQ(run(caught, "a.js"), 1);
  EXPECT_EQ(pauses(), 1);
}

TEST_F(CDPWaitTest, FreeingTheAgentInAPauseAtAnException) {
  ask(R"J("method":"Debugger.setPauseOnExceptions","params":{"state":"all"})J");
  freeInPause_ = true;
  EXPECT_EQ(run("var r; try { throw 6 } catch (e) { r = e } r", "a.js"), 6);
  EXPECT_EQ(waits_, 1);
}

// As in V8: at no exception, but at the statement debugger.
TEST_F(CDPWaitTest, SilentCallsDoNotStopAtExceptions) {
  ask(R"J("method":"Debugger.setPauseOnExceptions","params":{"state":"all"})J");
  const std::string f =
      R"J("functionDeclaration":"function () { debugger;\n throw 1 }","executionContextId":1)J";
  EXPECT_TRUE(has(call(f + R"J(,"silent":true)J"), "exceptionDetails"));
  EXPECT_EQ(pauses(), 1);
  sent_.clear();
  EXPECT_TRUE(has(call(f), "exceptionDetails"));
  EXPECT_EQ(pauses(), 2);
}

// A frontend that reloads the program finds its settings again.
TEST_F(CDPWaitTest, TheStateMovesToAnotherAgent) {
  ask(R"J("method":"Debugger.setPauseOnExceptions","params":{"state":"all"})J");
  breakpoint("i == 3");
  char *state = qjs_cdp_export_state(agent_);
  qjs_cdp_free(agent_);
  agent_ = qjs_cdp_new(ctx_, 1, &CDPTest::collect, static_cast<CDPTest *>(this));
  qjs_cdp_set_wait_hook(agent_, &CDPWaitTest::wait, this);
  qjs_cdp_import_state(agent_, state);
  free(state);
  sent_.clear();
  EXPECT_EQ(run(kLoop, "loop.js"), 45);
  EXPECT_EQ(pauses(), 1);
  EXPECT_EQ(run("try { throw 1 } catch (e) { 1 }", "a.js"), 1);
  EXPECT_EQ(pauses(), 2);
}

// --- an agent made after the program started ---------------------------------

class CDPLateTest : public CDPWaitTest {
 public:
  void SetUp() override {
    rt_ = JS_NewRuntime();
    JS_KeepScripts(rt_, true);
    ctx_ = JS_NewContext(rt_);
  }

  void attach() {
    agent_ = qjs_cdp_new(ctx_, 1, &CDPTest::collect, static_cast<CDPTest *>(this));
    qjs_cdp_set_wait_hook(agent_, &CDPWaitTest::wait, this);
    send(R"J({"id":1,"method":"Debugger.enable"})J");
  }

  void askForPause() {
    if (!agent_) attach();
    send(R"J({"id":70,"method":"Debugger.pause"})J");
  }

  void detach() {
    qjs_cdp_free(agent_);
    agent_ = nullptr;
  }

  void module(const std::string &source, const char *name) {
    JSValue v = JS_Eval(ctx_, source.c_str(), source.size(), name, JS_EVAL_TYPE_MODULE);
    ASSERT_FALSE(JS_IsException(v));
    JS_FreeValue(ctx_, v);
    drain();
  }

  /// Sets a breakpoint in a script by its name; whether it has a place.
  bool stopAt(const char *url, int line) {
    return ask(std::string(R"J("method":"Debugger.setBreakpointByUrl","params":{"url":")J") + url + R"J(","lineNumber":)J" +
               std::to_string(line) + "}").find("scriptId") != std::string::npos;
  }

  /// Where the program paused, as "line line ..." of the innermost frames.
  std::string places() {
    std::string all;
    std::lock_guard<std::mutex> guard(lock_);
    for (const auto &m : sent_) {
      if (m.find("Debugger.paused") == std::string::npos) continue;
      size_t at = m.find("\"location\":");
      at = m.find("\"lineNumber\":", at) + 13;
      all += (all.empty() ? "" : " ") + m.substr(at, m.find_first_of(",}", at) - at);
    }
    return all;
  }

  void warm(const char *call) {
    run("for (let i = 0; i < 20000; i++) " + std::string(call) + "; 0", "warm.js");
  }
};

TEST_F(CDPLateTest, AnAgentHearsOfTheScriptsThatRan) {
  run("function one() { return 1; } 0;\n//# sourceMappingURL=one.map", "one.js");
  run("  0;", "two.js");
  module("export function three() {}\nglobalThis.three = three;", "three.mjs");
  run("(0, eval)('function four() {}\\n//# sourceURL=four.js'); 0", "five.js");
  attach();
  std::string names;
  for (const auto &m : sent_)
    if (m.find("Debugger.scriptParsed") != std::string::npos) {
      const size_t at = m.find("\"url\":\"") + 7;
      names += m.substr(at, m.find('"', at) - at) + " ";
    }
  EXPECT_EQ(names, "one.js two.js three.mjs five.js four.js ");
  EXPECT_NE(find("one.js").find(R"J("sourceMapURL":"one.map")J"), std::string::npos) << find("one.js");
  EXPECT_NE(find("three.mjs").find(R"J("isModule":true)J"), std::string::npos) << find("three.mjs");
  const std::string source = ask(R"J("method":"Debugger.getScriptSource","params":{"scriptId":")J" + scriptId(find("two.js")) + "\"}");
  EXPECT_NE(source.find(R"J("scriptSource":"  0;")J"), std::string::npos) << source;
}

TEST_F(CDPLateTest, WithoutKeptScriptsThereAreNone) {
  JS_KeepScripts(rt_, false);
  run("function one() {} 0", "one.js");
  attach();
  EXPECT_EQ(find("one.js"), "");
}

// Scripts without functions go when there are many.
TEST_F(CDPLateTest, KeptScriptsWithoutFunctionsAreForgotten) {
  run("function stays() {} 0", "stays.js");
  for (int i = 0; i < 2000; i++) {
    run("0", "gone.js");
    if (i % 100 == 0) JS_RunGC(rt_);
  }
  attach();
  int n = 0;
  for (const auto &m : sent_) n += m.find("gone.js") != std::string::npos;
  EXPECT_NE(find("stays.js"), "");
  EXPECT_LT(n, 600);
}

TEST_F(CDPLateTest, FunctionsOfAScriptThatRanStop) {
  run("function outer(a) {\n"
      "  const g = () => {\n"
      "    return a + 1;\n"
      "  };\n"
      "  return g;\n"
      "}\n"
      "var made = outer(5);\n"
      "class K {\n"
      "  #x = 7;\n"
      "  y = this.#x + 1;\n"
      "  get x() {\n"
      "    return this.#x;\n"
      "  }\n"
      "  #p() {\n"
      "    return this.#x;\n"
      "  }\n"
      "  p() { return this.#p(); }\n"
      "}\n"
      "var k = new K(); made(); k.x; k.p(); 0", "old.js");
  warm("{ made(); outer(1)(); k.p(); k.x; new K(); }");
  attach();
  EXPECT_TRUE(stopAt("old.js", 2));
  EXPECT_EQ(run("made()", "a.js"), 6);
  EXPECT_EQ(places(), "2");
  EXPECT_EQ(run("outer(8)()", "b.js"), 9);
  EXPECT_EQ(places(), "2 2");
  EXPECT_TRUE(stopAt("old.js", 9));
  EXPECT_TRUE(stopAt("old.js", 11));
  EXPECT_TRUE(stopAt("old.js", 14));
  sent_.clear();
  EXPECT_EQ(run("k.x", "c.js"), 7);
  EXPECT_EQ(run("k.p()", "d.js"), 7);
  EXPECT_EQ(run("new K().y", "e.js"), 8);
  EXPECT_EQ(places(), "11 14 9");
  // and without the debugger it goes on
  qjs_cdp_free(agent_);
  agent_ = nullptr;
  EXPECT_EQ(run("made() + outer(1)() + k.p() + k.x + new K().y", "f.js"), 6 + 2 + 7 + 7 + 8);
}

TEST_F(CDPLateTest, AModuleThatRanStops) {
  module("let count = 0;\n"
         "export function add(n) {\n"
         "  count += n;\n"
         "  return count;\n"
         "}\n"
         "globalThis.add = add;", "old.mjs");
  attach();
  EXPECT_TRUE(stopAt("old.mjs", 2));
  EXPECT_EQ(run("add(2)", "a.js"), 2);
  EXPECT_EQ(run("add(3)", "a.js"), 5);
  EXPECT_EQ(places(), "2 2");
}

// What waits goes on with the code it has; the next call has the new one.
TEST_F(CDPLateTest, AnAsyncFunctionThatWaitedStopsInTheNextCall) {
  run("var go, sum = 0;\n"
      "async function f(n) {\n"
      "  sum += n;\n"
      "  await new Promise(r => { go = r; });\n"
      "  sum += n;\n"
      "}\n"
      "function* g(n) {\n"
      "  yield n;\n"
      "  yield n + 1;\n"
      "}\n"
      "f(1); var it = g(1); it.next(); 0", "old.js");
  attach();
  EXPECT_TRUE(stopAt("old.js", 4));
  EXPECT_TRUE(stopAt("old.js", 8));
  run("go(); 0", "a.js");
  drain();
  EXPECT_EQ(run("sum", "a.js"), 2);
  EXPECT_EQ(run("it.next().value", "a.js"), 2);
  EXPECT_EQ(places(), "");
  run("f(10); go(); 0", "b.js");
  drain();
  EXPECT_EQ(run("sum", "b.js"), 22);
  EXPECT_EQ(run("it = g(5); it.next(); it.next().value", "b.js"), 6);
  EXPECT_EQ(places(), "4 8");
}

TEST_F(CDPLateTest, AStepGoesIntoAScriptThatRan) {
  run("function inner() {\n  return 4;\n}\n0", "old.js");
  attach();
  answers_ = {R"J({"id":70,"method":"Debugger.stepInto"})J", R"J({"id":71,"method":"Debugger.stepInto"})J"};
  EXPECT_EQ(run("debugger;\ninner();", "a.js"), 4);
  EXPECT_EQ(places(), "0 1 1");
}

TEST_F(CDPLateTest, APauseStopsInAScriptThatRan) {
  run("function f() {\n  return 4;\n}\n0", "old.js");
  JSValue global = JS_GetGlobalObject(ctx_), f = JS_GetPropertyStr(ctx_, global, "f");
  attach();
  ask(R"J("method":"Debugger.pause")J");
  JS_FreeValue(ctx_, JS_Call(ctx_, f, global, 0, nullptr));
  EXPECT_EQ(places(), "1");
  JS_FreeValue(ctx_, f);
  JS_FreeValue(ctx_, global);
}

// A function that runs when the breakpoint comes goes on with its code, and stops in a later call: also when the program never ends.
TEST_F(CDPLateTest, AFunctionThatRunsStopsInALaterCall) {
  static CDPLateTest *self;
  self = this;
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(ctx_, global, "attach", JS_NewCFunction(ctx_, [](JSContext *, JSValueConst, int, JSValueConst *) {
    self->attach();
    self->stopAt("old.js", 2);
    return JS_UNDEFINED;
  }, "attach", 0));
  JS_FreeValue(ctx_, global);
  EXPECT_EQ(run("var k = 7;\nfunction tick(on, n) { if (on) attach(); let s = 0;\n  for (let i = 0; i < n; i++) s += k;\n  return s; }\n"
                "let sum = 0;\nfor (let i = 0; i < 200000 && !globalThis.done; i++) { sum += tick(i == 50000, 1); }\nsum / 7", "old.js"), 200000);
  EXPECT_GE(pauses(), 1);
  EXPECT_EQ(places().substr(0, 1), "2");
}

TEST_F(CDPLateTest, AFunctionThatRanStopsInTheNextTask) {
  static CDPLateTest *self;
  self = this;
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(ctx_, global, "attach", JS_NewCFunction(ctx_, [](JSContext *, JSValueConst, int, JSValueConst *) {
    self->attach();
    self->stopAt("old.js", 1);
    return JS_UNDEFINED;
  }, "attach", 0));
  JS_FreeValue(ctx_, global);
  EXPECT_EQ(run("function f(on) { if (on) attach();\n  return 5; }\nf(true)", "old.js"), 5);
  EXPECT_EQ(places(), "");
  drain();
  EXPECT_EQ(run("f(false)", "a.js"), 5);
  EXPECT_EQ(places(), "1");
}

// An agent from the start does nothing to the program before a frontend turns the debugger on, and the program has its code back afterwards.
TEST_F(CDPLateTest, AnAgentThatNobodyUsesLeavesTheProgramAlone) {
  agent_ = qjs_cdp_new(ctx_, 1, &CDPTest::collect, static_cast<CDPTest *>(this));
  qjs_cdp_set_wait_hook(agent_, &CDPWaitTest::wait, this);
  run("function f(n) {\n  let s = 0;\n  for (let i = 0; i < n; i++) s += i;\n  return s;\n}\n0", "f.js");
  EXPECT_EQ(find("f.js"), "");
#if defined(QJS_JIT_DEBUG) && QJS_JIT_DEBUG
  JSValue global = JS_GetGlobalObject(ctx_), f = JS_GetPropertyStr(ctx_, global, "f");
  auto compiled = [&] {
    JS_JITTestFunction(ctx_, f, 1);
    run("for (let i = 0; i < 50; i++) f(50); 0", "warm.js");
    JS_JITTestFunction(ctx_, f, 2);
    for (int i = 0; i < 500 && JS_JITTestFunction(ctx_, f, 0) != 2; i++) {
      run("f(50); 0", "warm.js");
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return JS_JITTestFunction(ctx_, f, 0);
  };
  EXPECT_EQ(compiled(), 2);
#endif
  for (int i = 0; i < 3; i++) {
    sent_.clear();
    send(R"J({"id":1,"method":"Debugger.enable"})J");
    EXPECT_NE(find("f.js"), "") << i;
    EXPECT_TRUE(stopAt("f.js", 3));
    EXPECT_EQ(run("f(3)", "a.js"), 3);
    EXPECT_EQ(places(), "3") << i;
#if defined(QJS_JIT_DEBUG) && QJS_JIT_DEBUG
    EXPECT_NE(compiled(), 2);
#endif
    qjs_cdp_free(agent_);
    EXPECT_EQ(run("f(4)", "b.js"), 6);
#if defined(QJS_JIT_DEBUG) && QJS_JIT_DEBUG
    EXPECT_EQ(compiled(), 2) << i;
#endif
    agent_ = qjs_cdp_new(ctx_, 1, &CDPTest::collect, static_cast<CDPTest *>(this));
    qjs_cdp_set_wait_hook(agent_, &CDPWaitTest::wait, this);
  }
#if defined(QJS_JIT_DEBUG) && QJS_JIT_DEBUG
  JS_FreeValue(ctx_, f);
  JS_FreeValue(ctx_, global);
#endif
}

// A session that turns the debugger off takes the stops away, also from what was compiled meanwhile.
TEST_F(CDPLateTest, ASessionThatLeavesTakesTheStopsAway) {
  QJSCDPClient client = {};
  client.opaque = this;
  client.send = [](void *opaque, void *, const char *json, size_t len) {
    collect(static_cast<CDPTest *>(opaque), nullptr, json, len);
  };
  run("function a() {\n  return 1;\n}\n0", "a.js");
  agent_ = qjs_cdp_new_agent(rt_, &client);
  QJSCDPContextInfo info = {};
  info.id = info.group = 1;
  qjs_cdp_context_created(agent_, ctx_, &info);
  qjs_cdp_set_wait_hook(agent_, &CDPWaitTest::wait, this);
  auto tell = [](QJSCDPSession *s, const char *m) { qjs_cdp_dispatch(s, m, strlen(m)); };
  for (int i = 0; i < 2; i++) {
    sent_.clear();
    QJSCDPSession *s = qjs_cdp_connect(agent_, 1, this, nullptr, true);
    tell(s, R"J({"id":1,"method":"Debugger.enable"})J");
    EXPECT_NE(find("a.js"), "") << i;
    run("function b() {\n  return 2;\n}\n0", "b.js");
    tell(s, R"J({"id":2,"method":"Debugger.disable"})J");
    EXPECT_EQ(run("a() + b()", "c.js"), 3);
    JS_RunGC(rt_);
    JSDebugStop *stops = nullptr;
    EXPECT_EQ(JS_GetDebugStops(ctx_, (uint32_t)atoi(scriptId(find("b.js")).c_str()), &stops), 0);
    js_free(ctx_, stops);
    qjs_cdp_disconnect(s);
  }
}

TEST_F(CDPLateTest, AWebAssemblyModuleChangesToo) {
  if (run("typeof WebAssembly === 'object' ? 1 : 0", "has.js") != 1) return;
  // $0 at 23 is exported as "a"
  run("var a = new WebAssembly.Instance(new WebAssembly.Module(new Uint8Array([0,97,115,109,1,0,0,0, 1,4,1,96,0,0, 3,2,1,0, 7,5,1,1,97,0,0,"
      " 10,5,1,3,0,1,11]))).exports.a; for (let i = 0; i < 100; i++) a(); 0", "module.js");
  for (int i = 0; i < 3; i++) {
    attach();
    const std::string parsed = find("\"WebAssembly\"");
    ASSERT_NE(parsed, "");
    send(R"J({"id":32,"method":"Debugger.setBreakpoint","params":{"location":{"scriptId":")J" + scriptId(parsed) + R"J(","lineNumber":0,"columnNumber":30}}})J");
    const int before = pauses();
    run("a(); 0", "call.js");
    EXPECT_EQ(pauses(), before + 1) << i;
    qjs_cdp_free(agent_);
    agent_ = nullptr;
    run("for (let i = 0; i < 100; i++) a(); 0", "call.js");
    sent_.clear();
  }
}

// The functions of a text given to eval() stop too, but not those of a direct one that use what is around it.
TEST_F(CDPLateTest, EvaluatedFunctionsStop) {
  run("(0, eval)('function e() {\\n  return 3;\\n}\\n//# sourceURL=e.js');\n"
      "var n = new Function('a', 'return a + 1;\\n//# sourceURL=n.js');\n"
      "function around(v) { return eval('(function () {\\n  return v;\\n})\\n//# sourceURL=d.js'); }\n"
      "var d = around(6), v = 1; d()", "old.js");
  attach();
  EXPECT_TRUE(stopAt("e.js", 1));
  EXPECT_TRUE(stopAt("n.js", 2));
  stopAt("d.js", 1);
  EXPECT_EQ(run("e() + n(1)", "a.js"), 5);
  EXPECT_EQ(places(), "1 2");
  EXPECT_EQ(run("d()", "b.js"), 6);
}

// Two classes made by the same text share the code of their initializers, and each keeps its own variables.
TEST_F(CDPLateTest, FunctionsKeepWhatTheyCaptured) {
  run("function make(n) {\n"
      "  let calls = 0, unused = n;\n"
      "  return {\n"
      "    add(m) {\n"
      "      calls++;\n"
      "      return n * 100 + m * 10 + calls;\n"
      "    },\n"
      "    n: () => n, calls: () => calls\n"
      "  };\n"
      "}\n"
      "var a = make(1), b = make(2); a.add(0); a.add(0); b.add(0); 0", "old.js");
  warm("{ a.n(); b.n(); }");
  attach();
  EXPECT_TRUE(stopAt("old.js", 5));
  EXPECT_EQ(run("a.add(3)", "a.js"), 133);
  EXPECT_EQ(run("b.add(4)", "a.js"), 242);
  EXPECT_EQ(run("a.calls() * 10 + b.calls()", "a.js"), 32);
  EXPECT_EQ(run("a.n() * 10 + b.n()", "a.js"), 12);
  EXPECT_EQ(places(), "5 5");
}

// What was read from bytecode is listed, without a source, and has no place to stop.
// A tagged template has one object for each place in the source, whatever code the function has, and the program can use it as a key.
TEST_F(CDPLateTest, ATemplateKeepsItsObject) {
  static CDPLateTest *self;
  static bool on;
  self = this;
  on = false;
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(ctx_, global, "change", JS_NewCFunction(ctx_, [](JSContext *, JSValueConst, int, JSValueConst *) {
    if (on) {
      self->detach();
    } else {
      self->attach();
      EXPECT_TRUE(self->stopAt("t.js", 19));
    }
    on = !on;
    return JS_UNDEFINED;
  }, "change", 0));
  JS_FreeValue(ctx_, global);
  run("const seen = new Map(), id = (o) => { if (!seen.has(o)) seen.set(o, seen.size); return seen.get(o); };\n"
      "function tag(s) { return s; }\n"
      "function f(x) { return tag`a${x}b`; }\n"
      "const g = () => { const h = () => tag`x`; return h(); };\n"
      "class A {\n"
      "  #p = 1; #q() { return tag`q`; }\n"
      "  static s = () => tag`st`;\n"
      "  own = tag`own`;\n"
      "  m() { return tag`m${this.#p}`; }\n"
      "  q() { return this.#q(); }\n"
      "}\n"
      "function two(x) { const list = [1, 2, 3, 4, 5, 6, 7, 8]; return x ? tag`one` : tag`two${list.length}`; }\n"
      "function* gen() { for (;;) yield tag`gen`; }\n"
      "function busy(c) { const a = tag`busy`; if (c) change(); return a === tag`busy` ? -1 : id(a) * 100 + id(place()); }\n"
      "function place() { return tag`place`; }\n"
      "function runs(c) { let r; for (let i = 0; i < 2; i++) { const o = tag`runs`; if (i == 1 && r !== o) return -1; r = o; if (c && i == 0) change(); } return id(r); }\n"
      "const make = () => () => tag`made`;\n"
      "globalThis.only = new WeakRef(make()());\n"
      "globalThis.key = new WeakMap([[make()(), 'kept']]);\n"
      "const a = new A, waits = gen();\n"
      "waits.next();\n"
      "globalThis.look = (c) => [f(1), g(), a.m(), new A().m(), a.q(), A.s(), a.own, new A().own, two(0), two(1), waits.next().value, gen().next().value].map(id)\n"
      "  .concat(runs(c), busy(false), runs(false), key.get(make()())).join(' ');\n"
      "globalThis.first = look(false);\n"
      "0",
      "t.js");
  for (int i = 0; i < 5; i++) {
    EXPECT_EQ(run("look(false) === first ? 1 : 0", "look.js"), 1) << i;
    // the functions get other code while one of them runs
    EXPECT_EQ(run("look(true) === first ? 1 : 0", "look.js"), 1) << i;
    drain();
    JS_RunGC(rt_);
    EXPECT_EQ(run("look(false) === first && new Set(first.split(' ')).size === 12 ? 1 : 0", "look.js"), 1) << i;
  }
  EXPECT_EQ(on, true);
}

// Who asks for a pause while the program runs gets it at once, also if that is in a short loop, and soon in one of WebAssembly without stops.
TEST_F(CDPLateTest, APauseIsTakenAtTheNextTurn) {
  static CDPLateTest *self;
  self = this;
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(ctx_, global, "ask", JS_NewCFunction(ctx_, [](JSContext *, JSValueConst, int, JSValueConst *) {
    self->askForPause();
    return JS_UNDEFINED;
  }, "ask", 0));
  JS_FreeValue(ctx_, global);
  EXPECT_EQ(run("var at = 0; ask(); for (at = 1; at < 100; at++); at", "loop.js"), 100);
  EXPECT_EQ(pauses(), 1);
  if (run("typeof WebAssembly === 'object' ? 1 : 0", "has.js") != 1) return;
  detach();
  // calls ask() and makes a million turns
  run("var m = new WebAssembly.Instance(new WebAssembly.Module(new Uint8Array([0,97,115,109,1,0,0,0, 1,4,1,96,0,0, 2,7,1,1,101,1,102,0,0, 3,2,1,0,"
      " 7,5,1,1,109,0,1, 10,26,1,24,1,1,127,16,0,65,192,132,61,33,0,3,64,32,0,65,1,107,34,0,13,0,11,11])), {e: {f: () => ask()}}).exports.m; 0", "module.js");
  sent_.clear();
  run("m(); 0", "call.js");
  EXPECT_EQ(pauses(), 1);
}

TEST_F(CDPLateTest, AScriptFromBytecodeIsListed) {
  size_t size = 0;
  const char *source = "function b() {\n  return 1;\n}\n0";
  JSValue code = JS_Eval(ctx_, source, strlen(source), "code.js", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
  uint8_t *data = JS_WriteObject(ctx_, &size, code, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_STRIP_SOURCE);
  JS_FreeValue(ctx_, code);
  ASSERT_NE(data, nullptr);
  JS_KeepScripts(rt_, false);
  JS_KeepScripts(rt_, true);
  code = JS_ReadObject(ctx_, data, size, JS_READ_OBJ_BYTECODE);
  js_free(ctx_, data);
  JS_FreeValue(ctx_, JS_EvalFunction(ctx_, code));
  attach();
  const std::string parsed = find("code.js");
  EXPECT_NE(parsed.find("scriptParsed"), std::string::npos) << parsed;
  EXPECT_NE(parsed.find(R"J("length":0)J"), std::string::npos) << parsed;
  EXPECT_FALSE(stopAt("code.js", 1));
  EXPECT_EQ(run("b()", "a.js"), 1);
}

// --- several contexts -------------------------------------------------------

class CDPContextsTest : public CDPWaitTest {
 protected:
  void SetUp() override {
    CDPWaitTest::SetUp();
    other_ = JS_NewContext(rt_);
    ASSERT_TRUE(qjs_cdp_add_context(agent_, other_, 2));
    runIn(other_, "var where = 'other'", "o.js");
    runIn(ctx_, "var where = 'first'", "f.js");
  }
  void TearDown() override {
    if (other_ != nullptr) dropOther();
    CDPWaitTest::TearDown();
  }
  void dropOther() {
    if (agent_ != nullptr) qjs_cdp_remove_context(agent_, other_);
    JS_FreeContext(other_);
    other_ = nullptr;
  }
  void runIn(JSContext *ctx, const char *source, const char *name) {
    JSValue v =
        JS_Eval(ctx, source, strlen(source), name, JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(v)) JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, v);
  }
  JSContext *other_ = nullptr;
};

TEST_F(CDPContextsTest, ARequestGoesToTheContextItNames) {
  const std::string e =
      R"J("method":"Runtime.evaluate","params":{"expression":"where")J";
  EXPECT_TRUE(has(ask(e + "}"), "first"));
  EXPECT_TRUE(has(ask(e + R"J(,"contextId":1})J"), "first"));
  EXPECT_TRUE(has(ask(e + R"J(,"contextId":2})J"), "other"));
  EXPECT_TRUE(has(ask(e + R"J(,"contextId":3})J"), "-32000"));
  EXPECT_TRUE(has(
      call(R"J("functionDeclaration":"() => where","executionContextId":2)J"),
      "other"));
  // a call on an object runs where the object was given out
  const std::string o = objectId(ask(
      R"J("method":"Runtime.evaluate","params":{"expression":"({})","contextId":2})J"));
  EXPECT_TRUE(has(
      call(
          R"J("functionDeclaration":"function () { return where }","objectId":")J" +
          o + "\""),
      "other"));
}

TEST_F(CDPContextsTest, EachContextStopsAndEvaluatesInItsOwnFrames) {
  qjs_cdp_script_loaded_in(agent_, ctx_, "same.js", "first");
  qjs_cdp_script_loaded_in(agent_, other_, "same.js", "other");
  const char *look =
      R"J({"id":5,"method":"Debugger.evaluateOnCallFrame","params":{"callFrameId":"0","expression":"where + 1"}})J";
  sent_.clear();
  answers_ = {look};
  runIn(other_, "debugger", "same.js");
  EXPECT_EQ(pauses(), 1);
  EXPECT_TRUE(has(find(R"J("id":5)J"), "other1"));
  EXPECT_TRUE(has(find("Debugger.scriptParsed"), R"J("executionContextId":2)J"));
  EXPECT_EQ(scriptId(find("Debugger.paused")), scriptId(find("Debugger.scriptParsed")));
  sent_.clear();
  answers_ = {look};
  runIn(ctx_, "debugger", "same.js");
  EXPECT_TRUE(has(find(R"J("id":5)J"), "first1"));
  EXPECT_TRUE(has(find("Debugger.scriptParsed"), R"J("executionContextId":1)J"));
  EXPECT_EQ(scriptId(find("Debugger.paused")), scriptId(find("Debugger.scriptParsed")));

  ask(R"J("method":"Debugger.setPauseOnExceptions","params":{"state":"all"})J");
  sent_.clear();
  runIn(other_, "throw 1", "same.js");
  EXPECT_EQ(pauses(), 1);
}

TEST_F(CDPContextsTest, ARemovedContextIsForgotten) {
  const std::string o = objectId(ask(
      R"J("method":"Runtime.evaluate","params":{"expression":"({})","contextId":2})J"));
  JSValue arg = JS_NewInt32(other_, 1);
  qjs_cdp_console_message_in(agent_, other_, "log", &arg, 1);
  EXPECT_TRUE(has(find("consoleAPICalled"), R"J("executionContextId":2)J"));
  dropOther();
  EXPECT_TRUE(has(
      ask(R"J("method":"Runtime.getProperties","params":{"objectId":")J" + o +
          "\"}"),
      R"J("error")J"));
  EXPECT_TRUE(has(
      ask(R"J("method":"Runtime.evaluate","params":{"expression":"1","contextId":2})J"),
      "-32000"));
  EXPECT_EQ(run("debugger; 3", "a.js"), 3);
  EXPECT_EQ(pauses(), 1);
}

TEST_F(CDPContextsTest, AContextOfAnotherRuntimeIsRefused) {
  JSRuntime *rt = JS_NewRuntime();
  JSContext *ctx = JS_NewContext(rt);
  EXPECT_FALSE(qjs_cdp_add_context(agent_, ctx, 3));
  JS_FreeContext(ctx);
  JS_FreeRuntime(rt);
}

}  // namespace

// --- the embedder's side ----------------------------------------------------

class CDPHostTest : public ::testing::Test {
 protected:
  void SetUp() override {
    rt_ = JS_NewRuntime();
    ctx_ = JS_NewContext(rt_);
    QJSCDPClient client = {};
    client.opaque = this;
    client.send = [](void *opaque, void *, const char *json, size_t len) {
      static_cast<CDPHostTest *>(opaque)->sent_.emplace_back(json, len);
    };
    client.other_method = [](void *opaque, void *session, const char *method, const char *params) -> char * {
      EXPECT_EQ(session, opaque);
      static_cast<CDPHostTest *>(opaque)->asked_ += std::string(method) + " " + (params ? params : "-") + "\n";
      return strcmp(method, "Network.enable") == 0 ? strdup("{\"mine\":true}") : nullptr;
    };
    agent_ = qjs_cdp_new_agent(rt_, &client);
    QJSCDPContextInfo info = {};
    info.group = 1;
    info.name = "test";
    ASSERT_NE(qjs_cdp_context_created(agent_, ctx_, &info), 0);
    session_ = qjs_cdp_connect(agent_, 1, this, nullptr, true);
  }
  void TearDown() override {
    qjs_cdp_disconnect(session_);
    qjs_cdp_remove_context(agent_, ctx_);
    qjs_cdp_free(agent_);
    JS_FreeContext(ctx_);
    JS_FreeRuntime(rt_);
  }
  /// What a request makes the agent send.
  std::string ask(const std::string &json) {
    sent_.clear();
    qjs_cdp_dispatch(session_, json.c_str(), json.size());
    std::string all;
    for (const auto &m : sent_) all += m + "\n";
    return all;
  }
  void run(const std::string &source) {
    JSValue v = JS_Eval(ctx_, source.c_str(), source.size(), "a.js", JS_EVAL_TYPE_GLOBAL);
    ASSERT_FALSE(JS_IsException(v));
    JS_FreeValue(ctx_, v);
  }
  JSRuntime *rt_ = nullptr;
  JSContext *ctx_ = nullptr;
  QJSCDPAgent *agent_ = nullptr;
  QJSCDPSession *session_ = nullptr;
  std::vector<std::string> sent_;
  std::string asked_;
};

TEST_F(CDPHostTest, AnswersTheMethodsThatTheAgentDoesNotHave) {
  EXPECT_EQ(ask(R"J({"id":1,"method":"Network.enable","params":{"a":[1]}})J"), "{\"id\":1,\"result\":{\"mine\":true}}\n");
  EXPECT_NE(ask(R"J({"id":2,"method":"Network.other"})J").find("'Network.other' wasn't found"), std::string::npos);
  EXPECT_NE(ask(R"J({"id":3,"method":"Runtime.enable"})J").find("\"id\":3,\"result\""), std::string::npos);
  EXPECT_EQ(asked_, "Network.enable {\"a\":[1]}\nNetwork.other -\n");
}

TEST_F(CDPHostTest, TheTextOfAnExceptionDoesNotRepeatIt) {
  ask(R"J({"id":1,"method":"Runtime.enable"})J");
  JSValue e = JS_NewError(ctx_);
  JS_SetPropertyStr(ctx_, e, "message", JS_NewString(ctx_, "mine"));
  sent_.clear();
  qjs_cdp_exception_thrown(agent_, ctx_, e, true);
  qjs_cdp_exception_thrown(agent_, ctx_, e, false);
  JS_FreeValue(ctx_, e);
  ASSERT_EQ(sent_.size(), 2u);
  EXPECT_NE(sent_[0].find(R"J("text":"Uncaught (in promise)",)J"), std::string::npos) << sent_[0];
  EXPECT_NE(sent_[1].find(R"J("text":"Uncaught",)J"), std::string::npos) << sent_[1];
}

/* DevTools forgets the pieces that come before the end of the progress. */
// With `stops_on_demand` nothing has stops before a session asks for them, and they stay when it goes.
TEST(CDPOnDemandTest, StopsComeWithTheFirstDebugger) {
  JSRuntime *rt = JS_NewRuntime();
  JSContext *ctx = JS_NewContext(rt);
  std::vector<std::string> sent;
  QJSCDPClient client = {};
  client.opaque = &sent;
  client.send = [](void *opaque, void *, const char *json, size_t len) {
    static_cast<std::vector<std::string> *>(opaque)->emplace_back(json, len);
  };
  client.stops_on_demand = true;
  QJSCDPAgent *agent = qjs_cdp_new_agent(rt, &client);
  QJSCDPContextInfo info = {};
  info.id = info.group = 1;
  ASSERT_NE(qjs_cdp_context_created(agent, ctx, &info), 0);
  auto run = [&](const char *name) {
    const std::string source = "function f() {\n  return 1;\n}\nf()";
    JSValue v = JS_Eval(ctx, source.c_str(), source.size(), name, JS_EVAL_TYPE_GLOBAL);
    EXPECT_FALSE(JS_IsException(v));
    JS_FreeValue(ctx, v);
  };
  auto tell = [](QJSCDPSession *s, const char *m) { qjs_cdp_dispatch(s, m, strlen(m)); };
  // the number of places in the script of that name
  auto stops = [&](const char *name) {
    for (const auto &m : sent) {
      const size_t at = m.find("\"scriptId\":\"");
      if (m.find("Debugger.scriptParsed") == std::string::npos || m.find(name) == std::string::npos || at == std::string::npos) continue;
      JSDebugStop *list = nullptr;
      const int n = JS_GetDebugStops(ctx, (uint32_t)atoi(m.c_str() + at + 12), &list);
      js_free(ctx, list);
      return n;
    }
    return -1;
  };
  run("before.js");
  QJSCDPSession *s = qjs_cdp_connect(agent, 1, &sent, nullptr, true);
  tell(s, R"J({"id":1,"method":"Runtime.enable"})J");
  run("no-debugger.js");
  tell(s, R"J({"id":2,"method":"Debugger.enable"})J");
  run("with.js");
  EXPECT_EQ(stops("before.js"), 0);
  EXPECT_EQ(stops("no-debugger.js"), 0);
  EXPECT_GT(stops("with.js"), 0);
  qjs_cdp_disconnect(s);
  run("after.js");
  sent.clear();
  s = qjs_cdp_connect(agent, 1, &sent, nullptr, true);
  tell(s, R"J({"id":1,"method":"Debugger.enable"})J");
  EXPECT_GT(stops("with.js"), 0);
  EXPECT_GT(stops("after.js"), 0);
  qjs_cdp_disconnect(s);
  qjs_cdp_remove_context(agent, ctx);
  qjs_cdp_free(agent);
  JS_FreeContext(ctx);
  JS_FreeRuntime(rt);
}

TEST_F(CDPHostTest, ASnapshotIsReadyBeforeItsFirstPiece) {
  run("var many = []; for (let i = 0; i < 40000; i++) many.push({ i, name: 'n' + i })");
  ask(R"J({"id":1,"method":"HeapProfiler.enable"})J");
  ask(R"J({"id":2,"method":"HeapProfiler.takeHeapSnapshot","params":{"reportProgress":true}})J");
  size_t ready = 0, first = 0, pieces = 0;
  for (size_t i = 0; i < sent_.size(); i++) {
    if (sent_[i].find("\"finished\":true") != std::string::npos) ready = i;
    if (sent_[i].find("addHeapSnapshotChunk") != std::string::npos && pieces++ == 0) first = i;
  }
  EXPECT_GT(pieces, 1u);
  EXPECT_GT(ready, 0u);
  EXPECT_LT(ready, first);
}

/* DevTools has a group "Function" for the functions; an object of that name would replace it. */
TEST_F(CDPHostTest, NoObjectOfASnapshotIsCalledFunction) {
  run("var it = Object.create(Function.prototype)");
  ask(R"J({"id":1,"method":"HeapProfiler.enable"})J");
  const std::string m = ask(R"J({"id":2,"method":"HeapProfiler.takeHeapSnapshot"})J");
  std::string all;
  for (const auto &one : sent_) {
    const size_t at = one.find("\"chunk\":\"");
    if (at == std::string::npos) continue;
    all += one.substr(at + 9, one.size() - at - 9 - 3);
  }
  /* node_fields: type (3 is an object, 5 a function), name, ... */
  size_t at = all.find("\\\"strings\\\":[");
  ASSERT_NE(at, std::string::npos);
  int index = 0;
  for (at = all.find("\\\"", at + 13); at != std::string::npos; index++) {
    const size_t end = all.find("\\\"", at + 2);
    ASSERT_NE(end, std::string::npos);
    if (all.substr(at + 2, end - at - 2) == "Function") break;
    at = all.find("\\\"", end + 2);
  }
  EXPECT_NE(all.find(",5," + std::to_string(index) + ","), std::string::npos);
  EXPECT_EQ(all.find("a,3," + std::to_string(index) + ","), std::string::npos) << index;
}

TEST_F(CDPHostTest, APrototypeIsNoInstanceOfItsClass) {
  const std::string m = ask(R"J({"id":1,"method":"Runtime.evaluate","params":{"expression":"class A {}; class B extends A {}; [A.prototype, B.prototype, new B, Map.prototype]","generatePreview":true}})J");
  EXPECT_NE(m.find(R"J("value":"Object"},{"name":"1","type":"object","value":"A"},{"name":"2","type":"object","value":"B"},{"name":"3","type":"object","value":"Map"})J"), std::string::npos) << m;
}

// The condition is false, and so says the frontend that nothing is to stop there.
TEST_F(CDPHostTest, AFalseConditionMutesThePausesOfTheHost) {
  JS_SetContextOpaque(ctx_, session_);
  qjs_cdp_set_wait_hook(agent_, [](void *opaque, bool paused) {
    const std::string resume = R"J({"id":9,"method":"Debugger.resume"})J";
    if (paused) qjs_cdp_dispatch(*static_cast<QJSCDPSession **>(opaque), resume.c_str(), resume.size());
  }, &session_);
  JSValue global = JS_GetGlobalObject(ctx_);
  JS_SetPropertyStr(ctx_, global, "touch", JS_NewCFunction(ctx_, [](JSContext *ctx, JSValueConst, int, JSValueConst *) {
    qjs_cdp_break_program(static_cast<QJSCDPSession *>(JS_GetContextOpaque(ctx)), ctx, "DOM", nullptr);
    return JS_UNDEFINED;
  }, "touch", 0));
  JS_FreeValue(ctx_, global);
  ask(R"J({"id":1,"method":"Debugger.enable"})J");
  ask(R"J({"id":2,"method":"Debugger.setBreakpointByUrl","params":{"url":"a.js","lineNumber":1,"condition":"false"}})J");
  run("0;\ntouch();\ntouch();");
  std::vector<std::string> pauses;
  for (const auto &m : sent_)
    if (m.find("Debugger.paused") != std::string::npos) pauses.push_back(m);
  ASSERT_EQ(pauses.size(), 1u);
  EXPECT_NE(pauses[0].find(R"J("lineNumber":2)J"), std::string::npos) << pauses[0];
}

TEST_F(CDPHostTest, FunctionsWithoutANameInTheirCodeHaveOneInReports) {
  ask(R"J({"id":1,"method":"Debugger.enable"})J");
  ask(R"J({"id":2,"method":"Profiler.enable"})J");
  ask(R"J({"id":3,"method":"Profiler.startPreciseCoverage","params":{"callCount":true}})J");
  run("class K { method() {} get acc() { return 1 } set acc(v) {} static st() {} #priv() {} call() { this.#priv() } arrow = () => 1 }\n"
      "const o = { lit() {}, prop: function () {}, arr: () => 1, get g() { return 1 } };\n"
      "o.later = function () {}; o.deep = {}; o . deep.er = () => 1; function Foo() { this.x = function () {} } Foo.prototype.bar = function () {};\n"
      "const k = new K; k.method(); k.acc; k.acc = 1; K.st(); k.call(); k.arrow(); o.lit(); o.prop(); o.arr(); o.g; o.later(); o.deep.er();\n"
      "const f = new Foo; f.x(); f.bar(); [1].map(() => 2);");
  const std::string m = ask(R"J({"id":4,"method":"Profiler.takePreciseCoverage"})J");
  for (const char *name : {"method", "get acc", "set acc", "st", "#priv", "call", "arrow", "lit", "prop", "arr", "get g", "o.later", "o.deep.er", "Foo.x", "Foo.bar", ""})
    EXPECT_NE(m.find(std::string("\"functionName\":\"") + name + "\""), std::string::npos) << name << "\n" << m;
}

// A value takes the name of what it is assigned to, whatever operator stands between; an argument and a function that is called at once do not.
TEST_F(CDPHostTest, AFunctionInAValueIsCalledAsTheVariable) {
  ask(R"J({"id":1,"method":"Debugger.enable"})J");
  ask(R"J({"id":2,"method":"Profiler.enable"})J");
  ask(R"J({"id":3,"method":"Profiler.startPreciseCoverage","params":{"callCount":true}})J");
  run("var comma = (0, function () {}), or = null || function () {}, cond = 1 ? () => 1 : 0, list = [function () {}], o = {}; o.member = 0 || (() => 1);\n"
      "const id = f => (f(), f), arg = id(function () { 'passed' }), made = new Promise(function () { 'made' }), now = (function () { 'now' })();\n"
      "o.arg = id(id(() => 'inner')); class K { field = null || (() => 1) } comma(); or(); cond(); list[0](); o.member(); new K().field();");
  const std::string m = ask(R"J({"id":4,"method":"Profiler.takePreciseCoverage"})J");
  for (const char *name : {"comma", "or", "cond", "list", "o.member", "field"})
    EXPECT_NE(m.find(std::string("\"functionName\":\"") + name + "\""), std::string::npos) << name << "\n" << m;
  for (const char *name : {"arg", "made", "now", "o.arg"})
    EXPECT_EQ(m.find(std::string("\"functionName\":\"") + name + "\""), std::string::npos) << name << "\n" << m;
}

#if QJS_EMBED
// Programs that expect V8 look at these texts.
TEST_F(CDPHostTest, ErrorsHaveTheTextsOfV8) {
  const auto text = [&](const std::string &code) {
    run("var text; try { " + code + "; text = 'none' } catch (e) { text = e.message }");
    return ask(R"J({"id":1,"method":"Runtime.evaluate","params":{"expression":"text"}})J");
  };
  const std::pair<const char *, const char *> all[] = {
      {"Promise.prototype.then.call(1)", "Method Promise.prototype.then called on incompatible receiver 1"},
      {"Promise.prototype.finally.call(1)", "Promise.prototype.finally called on non-object"},
      {"JSON.parse('ping')", R"(Unexpected token 'p', \"ping\" is not valid JSON)"},
      {"JSON.parse('trx')", R"(Unexpected token 'x', \"trx\" is not valid JSON)"},
      {"JSON.parse('tru')", "Unexpected end of JSON input"},
      {"JSON.parse('x'.repeat(60))", R"(Unexpected token 'x', \"xxxxxxxxxx\"... is not valid JSON)"},
      {"JSON.parse('[' + '1,'.repeat(9) + 'x,' + '1,'.repeat(9) + '1]')", R"(Unexpected token 'x', ...\"1,1,1,1,1,x,1,1,1,1,\"... is not valid JSON)"},
      {"JSON.parse(undefined)", R"(\"undefined\" is not valid JSON)"},
      {"JSON.parse('[1] 2')", "Unexpected non-whitespace character after JSON at position 4 (line 1 column 5)"},
      {"JSON.parse('{\"a\":1,}')", "Expected double-quoted property name in JSON at position 7 (line 1 column 8)"},
      {"JSON.parse('\"ab')", "Unterminated string in JSON at position 3 (line 1 column 4)"},
      {"new RegExp('(', 'yg')", "Invalid regular expression: /(/gy: Unterminated group"},
      {"new RegExp('[')", "Invalid regular expression: /[/: Unterminated character class"},
      {"new RegExp('a', 'xx')", "Invalid flags supplied to RegExp constructor 'xx'"},
      {"new RegExp('a'.repeat(400) + ')')", "a)/: Unmatched ')'"},
  };
  for (const auto &[code, expected] : all) EXPECT_NE(text(code).find(expected), std::string::npos) << code << "\n" << text(code);
}
#endif
