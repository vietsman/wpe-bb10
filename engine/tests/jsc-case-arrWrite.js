function work(a) {
    var s = 0;
    for (var j = 0; j < a.length; ++j) {
        if ("arrWrite" === "taRead" || "arrWrite" === "arrRead") s += a[j];
        else a[j] = j;
    }
    return s;
}
var isTyped = "arrWrite" === "taRead" || "arrWrite" === "taWrite";
var a = isTyped ? new Int32Array(2048) : [];
for (var i = 0; i < 2048; ++i) a[i] = i;
for (var w = 0; w < 20; ++w) work(a);
print("arrWrite ok: " + work(a));
