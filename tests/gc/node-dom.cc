// The nodes of run.c for Node, for a comparison of `programs.js dom`: native objects that hold JS values, on V8's heap for native objects, which its collector looks
// through, as in a browser. Without it that program uses plain objects in Node.
//   c++ -std=c++20 -O2 -shared -fPIC -I$(dirname $(dirname $(which node)))/include/node -o dom.node node-dom.cc
//   NODE_DOM=$PWD/dom.node node programs.js dom 10 300
#include <node.h>
#include <v8-cppgc.h>
#include <cppgc/allocation.h>
#include <cppgc/garbage-collected.h>
#include <cppgc/visitor.h>
#include <vector>

using v8::Context, v8::FunctionCallbackInfo, v8::Isolate, v8::Local, v8::Object, v8::Value;

class Node final : public cppgc::GarbageCollected<Node> {
public:
    std::vector<v8::TracedReference<Value>> v;

    void Trace(cppgc::Visitor *visitor) const
    {
        // the array may be moved while another thread reads it
        if (visitor->DeferTraceToMutatorThreadIfConcurrent(this, [](cppgc::Visitor *w, const void *p) { static_cast<const Node *>(p)->Trace(w); }, v.size() * sizeof(v[0])))
            return;
        for (const auto &e : v)
            visitor->Trace(e);
    }
};

static constexpr v8::CppHeapPointerTag tag = v8::CppHeapPointerTag::kDefaultTag;
static v8::Global<v8::FunctionTemplate> node_class;
static v8::Global<Value> held;

static Node *node_of(const FunctionCallbackInfo<Value> &a)
{
    return Object::Unwrap<tag, Node>(a.GetIsolate(), a[0].As<Object>());
}

static uint32_t index_of(const FunctionCallbackInfo<Value> &a)
{
    return a[1]->Uint32Value(a.GetIsolate()->GetCurrentContext()).FromJust();
}

static void create(const FunctionCallbackInfo<Value> &a)
{
    Isolate *I = a.GetIsolate();
    Local<Object> o = node_class.Get(I)->InstanceTemplate()->NewInstance(I->GetCurrentContext()).ToLocalChecked();

    Object::Wrap<tag>(I, o, cppgc::MakeGarbageCollected<Node>(I->GetCppHeap()->GetAllocationHandle()));
    a.GetReturnValue().Set(o);
}

static void add(const FunctionCallbackInfo<Value> &a)
{
    node_of(a)->v.emplace_back(a.GetIsolate(), a[1]);
}

static void set(const FunctionCallbackInfo<Value> &a)
{
    node_of(a)->v.at(index_of(a)).Reset(a.GetIsolate(), a[2]);
}

static void at(const FunctionCallbackInfo<Value> &a)
{
    Node *d = node_of(a);
    uint32_t i = index_of(a);

    if (i < d->v.size())
        a.GetReturnValue().Set(d->v[i].Get(a.GetIsolate()));
}

static void hold(const FunctionCallbackInfo<Value> &a)
{
    held.Reset(a.GetIsolate(), a[0]);
}

NODE_MODULE_INIT()
{
    Isolate *I = context->GetIsolate();
    Local<v8::FunctionTemplate> t = v8::FunctionTemplate::New(I);

    node_class.Reset(I, t);
    NODE_SET_METHOD(exports, "create", create);
    NODE_SET_METHOD(exports, "add", add);
    NODE_SET_METHOD(exports, "set", set);
    NODE_SET_METHOD(exports, "at", at);
    NODE_SET_METHOD(exports, "hold", hold);
}
