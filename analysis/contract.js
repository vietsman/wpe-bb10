const fs = require('fs');
const path = require('path');
const acorn = require('acorn');
const dir = 'modules';
const files = fs.readdirSync(dir).filter(f => f.endsWith('.js'));

const methods = new Map();   // name -> {count, argc:Set, args:Set, mods:Set}
const rpcOut = new Map(), rpcIn = new Map();
const evOn = new Map(), evEmit = new Map(), evOnce = new Map();

function lit(n){ return n && n.type==='Literal' ? JSON.stringify(n.value) : null; }
function src(code, n){ return code.slice(n.start, n.end).replace(/\s+/g,' ').slice(0,90); }
function key(map,k){ if(!map.has(k)) map.set(k,{count:0,mods:new Set(),args:new Set()}); return map.get(k); }

function walk(node, cb){
  if(!node || typeof node.type!=='string') return;
  cb(node);
  for(const k of Object.keys(node)){
    if(k==='start'||k==='end') continue;
    const v=node[k];
    if(Array.isArray(v)) v.forEach(x=>walk(x,cb));
    else if(v && typeof v==='object') walk(v,cb);
  }
}

for(const f of files){
  const code = fs.readFileSync(path.join(dir,f),'utf8');
  let ast;
  try { ast = acorn.parse(code,{ecmaVersion:2020}); } catch(e){ console.error('parse fail',f); continue; }
  const mod = f.replace(/\.js$/,'');
  walk(ast, node=>{
    if(node.type!=='CallExpression' || node.callee.type!=='MemberExpression') return;
    const prop = node.callee.property.type==='Identifier' ? node.callee.property.name : (node.callee.property.type==='Literal'?String(node.callee.property.value):null);
    const obj = node.callee.object;
    const objName = obj.type==='Identifier'?obj.name:
      (obj.type==='MemberExpression'&&obj.property.type==='Identifier'?obj.property.name:null);
    const a0 = lit(node.arguments[0]);

    // qnx.callExtensionMethod
    if(prop==='callExtensionMethod' && obj.type==='Identifier' && obj.name==='qnx' && a0!==null){
      const name = JSON.parse(a0);
      const e = key(methods,name); e.count++; e.mods.add(mod);
      e.args.add('(' + node.arguments.slice(1).map(x=>src(code,x)).join(', ') + ')');
      return;
    }
    // rpc
    if(prop==='postMessage' && a0!==null && objName==='rpc'){ key(rpcOut, JSON.parse(a0)).count++; return; }
    if((prop==='on'||prop==='once') && a0!==null && objName==='rpc'){ key(rpcIn, JSON.parse(a0)).count++; return; }
    // events
    if((prop==='on'||prop==='once'||prop==='emit'||prop==='un') && a0!==null){
      const m = prop==='emit'?evEmit:prop==='once'?evOnce:evOn;
      key(m, JSON.parse(a0)).count++;
    }
  });
}

function dumpMethods(){
  const rows=[...methods].sort((a,b)=>b[1].count-a[1].count);
  return rows.map(([n,v])=>{
    const args=[...v.args].sort((a,b)=>a.length-b.length).slice(0,4).join(' | ');
    return `${String(v.count).padStart(4)}  ${n}${args}`;
  }).join('\n');
}
const onNames=new Set([...evOn.keys()]);
const emitNames=new Set([...evEmit.keys()]);
const onceNames=new Set([...evOnce.keys()]);
const nativeOnly=[...new Set([...onNames,...onceNames])].filter(n=>!emitNames.has(n)).sort();

fs.writeFileSync('contract-methods.txt', dumpMethods());
fs.writeFileSync('contract-events.txt',
  '# listened (on/once) but never emitted in bundle (candidates: native -> JS)\n'+
  nativeOnly.join('\n')+
  '\n\n# all emitted in bundle\n'+[...emitNames].sort().join('\n'));
fs.writeFileSync('contract-rpc.txt',
  'OUT (JS -> native wp.view.rpc.postMessage)\n'+[...rpcOut.keys()].sort().join('\n')+
  '\n\nIN (native -> JS wp.view.rpc.emit)\n'+[...rpcIn.keys()].sort().join('\n'));
console.log('extension methods:', methods.size);
console.log('rpc out:', rpcOut.size, 'rpc in:', rpcIn.size);
console.log('events: on', onNames.size, 'emit', emitNames.size, 'native-only', nativeOnly.length);
console.log('\n--- namespaces ---');
const ns={}; for(const [n,v] of methods){ const k=n.split('.')[0]; ns[k]=(ns[k]||0)+v.count; }
console.log(Object.entries(ns).sort((a,b)=>b[1]-a[1]).map(([k,v])=>`${v}\t${k}`).join('\n'));
