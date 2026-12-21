// JSC JIT smoke test.  Run with --useJIT=true/--useDFGJIT=true and then false:
//   jsc --useJIT=true  --useDFGJIT=true  /engine/tests/jit-smoke.js
//   jsc --useJIT=false --useDFGJIT=false /engine/tests/jit-smoke.js
function work(n) {
    let x = 0;
    for (let i = 0; i < n; i++)
        x = (x + ((i * 2654435761) >>> 0)) >>> 0;
    return x;
}

function fib(n) {
    return n < 2 ? n : fib(n - 1) + fib(n - 2);
}

function typed(n) {
    const a = new Float64Array(n);
    for (let i = 0; i < n; i++)
        a[i] = i * 0.5;
    let s = 0;
    for (let i = 0; i < n; i++)
        s += Math.sin(a[i]);
    return s;
}

const t0 = Date.now();
let checksum = 0;
for (let i = 0; i < 20; i++)
    checksum += work(1000000);
const t1 = Date.now();

const f = fib(32);
const t2 = Date.now();

const ty = typed(1000000);
const t3 = Date.now();

print(JSON.stringify({
    work_ms: t1 - t0,
    fib_ms: t2 - t1,
    typed_ms: t3 - t2,
    checksum: checksum,
    fib: f,
    typed: ty
}));
