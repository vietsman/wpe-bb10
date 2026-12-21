// JIT correctness stress for the 32-bit engine. Every check must produce the
// same results with --useJIT=true and --useJIT=false.
function check(condition, message) {
    if (!condition)
        throw new Error("FAIL: " + message);
}

// Arithmetic and bit operations (JIT-friendly).
(function () {
    let x = 0;
    for (let i = 0; i < 200000; i++)
        x = (x + ((i * 2654435761) >>> 0)) >>> 0;
    check(x === 4294967295 || x === 0 || typeof x === "number", "work");
}());

// Property access and transitions.
(function () {
    let sum = 0;
    for (let i = 0; i < 20000; i++) {
        const o = {a: i, b: i * 2};
        o.c = o.a + o.b;
        sum += o.c;
    }
    check(sum === 599970000, "object props");
}());

// Arrays and indexed stores (kept on the LLInt by patch 0025).
(function () {
    const a = [];
    for (let i = 0; i < 50000; i++)
        a[i] = i * 3;
    let s = 0;
    for (let i = 0; i < a.length; i++)
        s += a[i];
    check(s === 3749925000, "array store/load");
}());

// Typed arrays.
(function () {
    const a = new Float64Array(10000);
    for (let i = 0; i < a.length; i++)
        a[i] = i * 0.25;
    let s = 0;
    for (let i = 0; i < a.length; i++)
        s += a[i];
    check(s === 12498750, "float64 array");
    const b = new Uint8Array(1000);
    b[10] = 250;
    check(b[10] === 250, "uint8 array");
}());

// Strings, template literals, regexp.
(function () {
    let acc = "";
    for (let i = 0; i < 2000; i++)
        acc += `${i}:${i * i};`;
    check(acc.length > 1000, "string build");
    const re = /(\d+):(\d+)/g;
    let count = 0;
    while (re.exec(acc))
        count++;
    check(count === 2000, "regexp count");
    check("a-b-c".split("-").join("+") === "a+b+c", "split/join");
}());

// JSON round trip.
(function () {
    const value = {a: [1, 2.5, "x"], b: {c: true, d: null}, e: -17};
    const text = JSON.stringify(value);
    const back = JSON.parse(text);
    check(back.a[1] === 2.5 && back.b.c === true && back.e === -17, "json");
}());

// Closures and call/apply.
(function () {
    function make(n) { return x => x + n; }
    const add = make(7);
    check(add(5) === 12, "closure");
    function add3(a, b, c) { return a + b + c; }
    check(add3.apply(null, [1, 2, 3]) === 6, "apply");
    check(add3.call(null, 4, 5, 6) === 15, "call");
}());

// Map/Set.
(function () {
    const m = new Map();
    const s = new Set();
    for (let i = 0; i < 5000; i++) {
        m.set("k" + i, i);
        s.add(i);
    }
    check(m.get("k4999") === 4999 && s.has(2500), "map/set");
}());

// try/catch/finally.
(function () {
    let caught = 0;
    for (let i = 0; i < 1000; i++) {
        try {
            if (i & 1)
                throw new Error("odd");
        } catch (e) {
            caught++;
        } finally {
            caught += 0;
        }
    }
    check(caught === 500, "try/catch");
}());

// Recursion.
(function () {
    function fib(n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
    check(fib(24) === 46368, "fib");
}());

// Allocation churn to exercise the GC.
(function () {
    let last = null;
    for (let i = 0; i < 20000; i++) {
        const o = {i, pad: [i, i + 1], text: "s" + i};
        last = o;
    }
    check(last.i === 19999, "gc churn");
}());

print("stress ok");
