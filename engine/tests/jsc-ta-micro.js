function taRead(a) {
    var sum = 0;
    for (var r = 0; r < 2000; ++r)
        for (var j = 0; j < 1024; ++j) sum += a[j];
    return sum;
}
function arrRead(a) {
    var sum = 0;
    for (var r = 0; r < 2000; ++r)
        for (var j = 0; j < 1024; ++j) sum += a[j];
    return sum;
}
function makeTA() { return new Int32Array(1024); }
function makeArr() { var a = []; for (var i = 0; i < 1024; ++i) a[i] = i; return a; }

var ta = makeTA();
for (var i = 0; i < 1024; ++i) ta[i] = i;
var arr = makeArr();

var t = Date.now(); var s1 = taRead(ta); var taMs = Date.now() - t;
t = Date.now(); var s2 = arrRead(arr); var arrMs = Date.now() - t;
print("typed-read: " + taMs + " ms (" + s1 + ")  normal-read: " + arrMs + " ms (" + s2 + ")");
