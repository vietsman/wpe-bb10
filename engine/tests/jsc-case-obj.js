function work(o) { return o.x + o.y; }
var o = { x: 1, y: 2 };
for (var w = 0; w < 20; ++w) work(o);
print("obj ok: " + work(o));
