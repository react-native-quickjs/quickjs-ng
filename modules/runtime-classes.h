/*
 * Copyright (c) Ammar Ahmed.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 *
 * The class ids of a module, for each runtime.
 *
 * A runtime counts its class ids itself, so an id that one runtime gave can
 * belong to another class in the next one. A module that kept its ids in
 * static variables would take a foreign object for its own as soon as a
 * process has two runtimes that make their classes in a different order, or
 * at the same time on two threads.
 */

#ifndef QJS_MODULES_RUNTIME_CLASSES_H
#define QJS_MODULES_RUNTIME_CLASSES_H

#include <atomic>
#include <cstdint>
#include <mutex>
#include <unordered_map>

#include "quickjs.h"

namespace qjs {

/** `Module` is a type that only serves to tell modules apart; `Count` is how many classes it has. */
template <typename Module, int Count>
class RuntimeClasses {
 public:
  struct Ids {
    JSClassID id[Count];
  };

  /** Makes the classes in a runtime that does not have them yet. False: out of memory. */
  static bool install(JSRuntime *rt, const JSClassDef (&defs)[Count]) {
    std::lock_guard<std::mutex> lock(mutex());
    if (table().count(rt) != 0) return true;
    Ids ids{};
    for (int i = 0; i < Count; i++) {
      JS_NewClassID(rt, &ids.id[i]);
      if (JS_NewClass(rt, ids.id[i], &defs[i]) < 0) return false;
    }
    if (JS_AddRuntimeFinalizer(rt, forget, nullptr) < 0) return false;
    table()[rt] = ids;
    return true;
  }

  /** The id of class `i`, or JS_INVALID_CLASS_ID in a runtime without the module. */
  static JSClassID id(JSRuntime *rt, int i) {
    /* A runtime runs on one thread at a time, and nearly every call asks for the runtime of the call before. */
    thread_local JSRuntime *lastRuntime = nullptr;
    thread_local uint64_t lastFreed = 0;
    thread_local Ids last{};
    /* The address of a freed runtime can be that of a new one. */
    const uint64_t now = freed().load(std::memory_order_acquire);
    if (lastRuntime != rt || lastFreed != now) {
      std::lock_guard<std::mutex> lock(mutex());
      const auto found = table().find(rt);
      if (found == table().end()) return JS_INVALID_CLASS_ID;
      last = found->second;
      lastRuntime = rt;
      lastFreed = now;
    }
    return last.id[i];
  }

 private:
  static void forget(JSRuntime *rt, void *) {
    std::lock_guard<std::mutex> lock(mutex());
    table().erase(rt);
    freed().fetch_add(1, std::memory_order_release);
  }
  static std::mutex &mutex() {
    static std::mutex m;
    return m;
  }
  /* Never destroyed: a runtime may be freed while the process ends. */
  static std::unordered_map<JSRuntime *, Ids> &table() {
    static auto *t = new std::unordered_map<JSRuntime *, Ids>;
    return *t;
  }
  static std::atomic<uint64_t> &freed() {
    static std::atomic<uint64_t> n{0};
    return n;
  }
};

}  // namespace qjs

#endif /* QJS_MODULES_RUNTIME_CLASSES_H */
