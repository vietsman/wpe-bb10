const fs=require('fs'),path=require('path'),acorn=require('acorn');
const files=fs.readdirSync('modules').filter(f=>f.endsWith('.js'));
const used=new Map(); // method -> {mods, ctx}
function note(m,mod,ctx){ if(!used.has(m)) used.set(m,{mods:new Set(),ctx:new Set()}); const e=used.get(m); e.mods.add(mod); if(ctx)e.ctx.add(ctx); }
for(const f of files){
  const code=fs.readFileSync(path.join('modules',f),'utf8'); let ast; try{ast=acorn.parse(code,{ecmaVersion:2020});}catch(e){continue;}
  const mod=f.replace(/\.js$/,'');
  (function walk(node,parent,key){
    if(!node||typeof node.type!=='string')return;
    if(node.type==='CallExpression'&&node.callee.type==='MemberExpression'&&node.callee.property.type==='Identifier'&&node.callee.property.name==='callExtensionMethod'&&node.callee.object.name==='qnx'&&node.arguments[0]&&node.arguments[0].type==='Literal'){
      const name=node.arguments[0].value;
      let p=parent,k=key,ctx=null;
      if(p){
        if(p.type==='VariableDeclarator') ctx='var '+(p.id.type==='Identifier'?p.id.name:'?');
        else if(p.type==='ReturnStatement') ctx='return';
        else if(p.type==='AssignmentExpression') ctx='assign '+(p.left.type==='Identifier'?p.left.name:'?');
        else if(p.type==='CallExpression') ctx='arg to '+(p.callee.type==='Identifier'?p.callee.name:(p.callee.property&&p.callee.property.name)||'?');
        else if(p.type==='BinaryExpression') ctx='binary '+p.operator;
        else if(p.type==='UnaryExpression') ctx='unary '+p.operator;
        else if(p.type==='MemberExpression') ctx='member';
        else if(p.type==='IfStatement') ctx='if';
        else if(p.type==='ConditionalExpression') ctx='ternary';
        else if(p.type==='LogicalExpression') ctx='logical';
        else if(p.type==='SwitchStatement') ctx='switch';
      }
      if(ctx) note(name,mod,ctx);
    }
    for(const k of Object.keys(node)){ if(k==='start'||k==='end')continue; const v=node[k];
      if(Array.isArray(v)) v.forEach((x,i)=>walk(x,node,k+'['+i+']'));
      else if(v&&typeof v==='object') walk(v,node,k);
    }
  })(ast,null,null);
}
const rows=[...used].sort((a,b)=>a[0].localeCompare(b[0]));
fs.writeFileSync('contract-returns.txt',rows.map(([n,e])=>`${n}  <-  ${[...e.ctx].join('; ')}  [${e.mods.size} mods]`).join('\n'));
console.log('methods whose result is used:',used.size);
console.log(rows.slice(0,60).map(([n,e])=>`${n}\t${[...e.ctx].join('; ')}`).join('\n'));
