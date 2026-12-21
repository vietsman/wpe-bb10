function taRead(a) { var s = 0; for (var j = 0; j < a.length; ++j) s += a[j]; return s; }
function arrRead(a) { var s = 0; for (var j = 0; j < a.length; ++j) s += a[j]; return s; }
function taWrite(a) { for (var j = 0; j < a.length; ++j) a[j] = j; }
function arrWrite(a) { for (var j = 0; j < a.length; ++j) a[j] = j; }
function time(fn, arg, reps) {
    var t = Date.now();
    for (var i = 0; i < reps; ++i) fn(arg);
    return Date.now() - t;
}
var ta = new Int32Array(2048);
var arr = [];
for (var i = 0; i < 2048; ++i) arr[i] = i;
for (var w = 0; w < 10; ++w) { taRead(ta); arrRead(arr); taWrite(ta); arrWrite(arr); }
print("taRead:   " + time(taRead, ta, 200) + " ms");
print("arrRead:  " + time(arrRead, arr, 200) + " ms");
print("taWrite:  " + time(taWrite, ta, 200) + " ms");
print("arrWrite: " + time(arrWrite, arr, 200) + " ms");
