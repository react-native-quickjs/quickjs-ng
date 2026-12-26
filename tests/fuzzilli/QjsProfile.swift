// Fuzzilli's profile for this engine, in place of the one it has for QuickJS. The program is tests/fuzzilli/reprl.c.

private let gcGenerator = CodeGenerator("GcGenerator") { b in
    b.callFunction(b.createNamedVariable(forBuiltin: "gc"))
}

// Runs a function twice while the JIT watches, compiles it and calls it with what it saw or with other values.
private func compileGenerator(_ name: String, exits: ClosedRange<Int64>) -> CodeGenerator {
    return CodeGenerator(name, inputs: .required(.function())) { b, f in
        let seen = b.randomArguments(forCalling: f)
        let other = b.randomArguments(forCalling: f)
        let guarded = probability(0.5)

        b.callFunction(b.createNamedVariable(forBuiltin: "jitWatch"), withArgs: [f])
        b.callFunction(f, withArgs: seen, guard: guarded)
        b.callFunction(f, withArgs: seen, guard: guarded)
        b.callFunction(
            b.createNamedVariable(forBuiltin: "jitCompile"),
            withArgs: [f, b.loadInt(Int64.random(in: exits))])
        b.callFunction(f, withArgs: seen, guard: guarded)
        if probability(0.3) {
            b.callFunction(b.createNamedVariable(forBuiltin: "gc"))
        }
        b.callFunction(f, withArgs: other, guard: true)
    }
}

// Until the JIT compiles it by itself, also in the middle of a loop.
private let hotLoopGenerator = CodeGenerator("HotLoopGenerator", inputs: .required(.function())) {
    b, f in
    let arguments = b.randomArguments(forCalling: f)
    b.buildRepeatLoop(n: 60) { _ in
        b.callFunction(f, withArgs: arguments, guard: true)
    }
}

let qjsProfile = Profile(
    processArgs: { _ in
        ["--reprl"]
    },

    processArgsReference: nil,

    // compiled at once, on the same thread, and checked; a nursery that is full soon
    processEnv: [
        "QJS_JIT_SYNC": "1",
        "QJS_JIT_VERIFY": "1",
        "QJS_JIT_TICK": "40",
        "QJS_Y_NCH": "2",
    ],

    maxExecsBeforeRespawn: 1000,

    timeout: Timeout.value(500),

    codePrefix: """
        """,

    codeSuffix: """
        gc();
        """,

    ecmaVersion: ECMAScriptVersion.es6,

    startupTests: [
        ("fuzzilli('FUZZILLI_PRINT', 'test')", .shouldSucceed),
        ("function f(a) { return a + 1 } jitWatch(f); f(1); f(2); jitCompile(f, 3); f('a'); gc()", .shouldSucceed),
        ("fuzzilli('FUZZILLI_CRASH', 0)", .shouldCrash),
        ("fuzzilli('FUZZILLI_CRASH', 1)", .shouldCrash),
    ],

    additionalCodeGenerators: [
        (gcGenerator, 10),
        (compileGenerator("JitCompileGenerator", exits: 0...0), 15),
        (compileGenerator("JitExitGenerator", exits: 1...12), 10),
        (hotLoopGenerator, 5),
    ],

    additionalProgramTemplates: WeightedList<ProgramTemplate>([]),

    disabledCodeGenerators: [],

    disabledMutators: [],

    additionalBuiltins: [
        "gc": .function([] => .undefined),
        "jitWatch": .function([.function()] => .undefined),
        "jitCompile": .function([.function(), .opt(.integer)] => .undefined),
    ],

    additionalObjectGroups: [],

    additionalEnumerations: [],

    additionalOptionsBags: [],

    optionalPostProcessor: nil
)
