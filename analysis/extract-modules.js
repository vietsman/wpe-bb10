const fs = require('fs');
const acorn = require('acorn');
const src = fs.readFileSync('../sys.browser.gYABgJYFHAzbeFMPCCpYWBtHAm0/native/chrome/browser.js', 'utf8');
const ast = acorn.parse(src, { ecmaVersion: 2020, sourceType: 'script' });
const mods = [];
function walk(node) {
  if (!node || typeof node.type !== 'string') return;
  if (node.type === 'CallExpression' && node.callee.type === 'Identifier' && node.callee.name === 'define' &&
      node.arguments[0] && node.arguments[0].type === 'Literal' && typeof node.arguments[0].value === 'string') {
    mods.push({ name: node.arguments[0].value, start: node.start, end: node.end });
  }
  for (const k of Object.keys(node)) {
    if (k === 'start' || k === 'end') continue;
    const v = node[k];
    if (Array.isArray(v)) v.forEach(walk);
    else if (v && typeof v === 'object') walk(v);
  }
}
walk(ast);
fs.mkdirSync('modules', { recursive: true });
const idx = [];
for (const m of mods) {
  const body = src.slice(m.start, m.end);
  const file = 'modules/' + m.name.replace(/[^A-Za-z0-9_.-]/g, '_') + '.js';
  fs.writeFileSync(file, body);
  idx.push([m.name, body.length, file]);
}
idx.sort((a,b)=>b[1]-a[1]);
fs.writeFileSync('modules/INDEX.txt', idx.map(([n,s,f])=>`${String(s).padStart(8)}  ${n}`).join('\n')+'\n');
console.log('modules:', mods.length);
console.log(idx.slice(0,15).map(x=>x[1]+'\t'+x[0]).join('\n'));
