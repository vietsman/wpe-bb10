// Repro for the 32-bit typed-array and indexed-store JIT crashes.
// Run with: jsc --useBaselineJIT=true --thresholdForJITAfterWarmUp=1 --thresholdForJITSoon=1
var which = "all";

function typedArray() {
    var a = new Int32Array(16);
    for (var i = 0; i < a.length; ++i) a[i] = i;
    var sum = 0;
    for (var r = 0; r < 2000; ++r)
        for (var j = 0; j < a.length; ++j) sum += a[j];
    return sum;
}

function typedArrayFloat() {
    var a = new Float64Array(16);
    for (var i = 0; i < a.length; ++i) a[i] = i * 0.5;
    var sum = 0;
    for (var r = 0; r < 2000; ++r)
        for (var j = 0; j < a.length; ++j) sum += a[j];
    return sum;
}

function putByVal() {
    var a = [];
    for (var r = 0; r < 200; ++r)
        for (var i = 0; i < 500; ++i) a[i] = i + r;
    return a.length;
}

if (which === "all" || which === "typed") { print("typed-int32:", typedArray()); }
if (which === "all" || which === "typedf") { print("typed-float64:", typedArrayFloat()); }
if (which === "all" || which === "put") { print("put-by-val:", putByVal()); }
print("done");
