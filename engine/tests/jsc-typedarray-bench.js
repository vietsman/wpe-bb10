// JS performance benchmark for the BB10 JSC baseline JIT.
// Exercises the paths currently disabled on 32-bit: typed-array element
// access and indexed stores (put_by_val).
function now() { return Date.now(); }

function bench(name, fn) {
    var t = now();
    var result = fn();
    print(name + ": " + (now() - t) + " ms (" + result + ")");
}

bench("typed-array-int32", function () {
    var a = new Int32Array(1 << 20);
    for (var i = 0; i < a.length; ++i) a[i] = i;
    var sum = 0;
    for (var round = 0; round < 8; ++round)
        for (var j = 0; j < a.length; ++j) sum += a[j];
    return sum;
});

bench("typed-array-float64", function () {
    var a = new Float64Array(1 << 20);
    for (var i = 0; i < a.length; ++i) a[i] = i * 0.5;
    var sum = 0;
    for (var round = 0; round < 8; ++round)
        for (var j = 0; j < a.length; ++j) sum += a[j];
    return Math.round(sum);
});

bench("array-indexed-store", function () {
    var a = [];
    for (var round = 0; round < 8; ++round)
        for (var i = 0; i < (1 << 19); ++i) a[i] = i;
    return a.length;
});

bench("object-indexed-store", function () {
    var o = {};
    for (var round = 0; round < 8; ++round)
        for (var i = 0; i < (1 << 18); ++i) o[i] = i;
    var sum = 0;
    for (var k in o) sum += o[k];
    return sum;
});

bench("string-ops", function () {
    var s = "";
    for (var i = 0; i < 20000; ++i) s += "x";
    return s.length;
});
