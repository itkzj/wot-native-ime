// Exercise the production callback after the stock SetList has filled and formatted each visible row.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const src = fs.readFileSync(__dirname + '/../StockCandidatePosition.as', 'utf8');
function method(name, params) {
    const start = src.indexOf('function ' + name + '(');
    if (start < 0) return null;
    const body = src.slice(src.indexOf('{',start)+1, src.indexOf('\n        }',start))
        .replace(/(var \w+|catch \(\w+):\w+/g,'$1').replace(/ as \w+/g,'')
        .replace(/for each \(([^)]+) in ([^)]+)\)/g,'for ($1 of $2)').replace(/super\./g,'stock.');
    return new Function('env', ...params, 'with(env){' + body + '}');
}
const render = method('DisplayCallback',['selected']);
const position = method('RepositionWindow',['x','bottom','readingHeight','top','width','height']);
const props = method('SetCandidateListProps',['color','selectedColor','background','selectedBackground','size','indexBackground','selectedIndexBackground']);
const create = method('CreateList',['count','first']);
function replay(scene) {
    let formats = 0, wraps = 0, paints = 0, made = 0;
    const skin = {font:'Microsoft YaHei',color:0xdcd8cb,size:14};
    const label = text => ({text, wrap:false, get width(){return this.wrap ? this.limit : this.text.length*10+4;},
        set width(n){this.limit=n;},get height(){return this.wrap?40:18;},get wordWrap(){return this.wrap;},
        set wordWrap(b){if(this.wrap!==b)wraps++;this.wrap=b;},setTextFormat(f){formats++;this.applied=f;}});
    let normal, active, fontSize;
    const env = {rowFormat:skin, TextFieldAutoSize:{LEFT:'left'},stage:{stageWidth:320,scaleX:1},
        candListHeight:0,isCandListOpen:false,CandidateSkin:{rowHeight:n=>Math.max(n,22),paint:()=>paints++},
        stock:{SetCandidateListProps(c,s,b,sb,z){normal=c;active=s;fontSize=z;},CreateList(n){
            normal=0;active=0xffffff;fontSize=26;
            const rows=Array.from({length:n},(_,i)=>({ID:label(String(i+1)),Value:label('候选'), visible:true,
                bkGround_mc:{},RowNumberBackground_mc:{}}));
            made+=n;env.list_mc={rows,graphics:{},numChildren:n,getChildByName:k=>rows[Number(k.slice(9))]};
        }}};
    const domain = {hasDefinition:()=>false};
    const fieldY = scene==='battle' ? 718 : 318;
    const field = {type:'input',multiline:false,root:{loaderInfo:{applicationDomain:domain}},
        getBounds:()=>({left:50,right:220,top:fieldY,bottom:fieldY+18,width:170,height:18})};
    field.parent = scene==='battle' ? {messageInputField:field} : {};
    env.stage = field.stage = {focus:field,stageWidth:640,stageHeight:2000,scaleX:2,scaleY:2};
    let placements=0;
    Object.assign(env,{focusedInput:()=>field,placeAtField:()=>-1,loaderInfo:{applicationDomain:domain},reportedCorrection:true,TextFieldType:{INPUT:'input'},
        stageToList:(x,y)=>({x,y}), includesCaret:(b,x,y)=>x>=b.left&&x<=b.right&&y>=b.top&&y<=b.bottom,
        Rectangle:class {constructor(x,y,w,h){Object.assign(this,{left:x,top:y,right:x+w,bottom:y+h});}}});
    env.stock.RepositionWindow=(x,y)=>{ placements++; env.list_mc.x=x; env.list_mc.y=y+5; return false; };
    env.SetCandidateListProps=(...args)=>(props ? props(env,...args) : env.stock.SetCandidateListProps(...args));
    (create ? create(env,5,1) : env.stock.CreateList(5,1));
    env.list_mc.getBounds=()=>({left:env.list_mc.x,top:env.list_mc.y,width:env.list_mc.skinWidth,height:env.candListHeight});
    for(let i=0;i<240;i++){
        if(i===100)env.SetCandidateListProps(1,2,3,4,26,5,6);
        const rows=env.list_mc.rows, selected=i%5;
        rows[0].Value.text=String.fromCharCode(0x4e00+i); rows[4].Value.text='长'.repeat(50);
        for(let j=0;j<rows.length;j++){
            const r=rows[j], f={...(r.Value.defaultTextFormat||{}),color:j===selected?active:normal,size:fontSize};
            r.Value.applied=r.ID.applied=f;
        }
        render(env,selected);
        position(env,192,scene==='battle'?504:(fieldY+18)*2,0,scene==='battle'?486:fieldY*2,640,2000);
        assert.equal(env.list_mc.y,fieldY+23);
        assert.ok(rows[4].Value.wordWrap);
        for(const r of rows)for(const f of [r.ID,r.Value])assert.deepEqual(f.applied,skin);
    }
    console.log(scene, {formats,wraps,paints,made,placements});
    assert.equal(placements,240);
    assert.equal(made,5);
    assert.equal(paints,240); // Selection moves each time; all highlight changes are drawn.
    const measured = {formats,wraps};
    const wide = env.list_mc.rows[4].Value;
    env.stage.stageWidth=1600;
    render(env,0);
    assert.equal(wide.wordWrap,false);
    env.stage.stageWidth=640;
    render(env,0);
    assert.equal(wide.wordWrap,true);
    wide.text='短';
    render(env,0);
    assert.equal(wide.wordWrap,false);
    return measured;
}
function replayFirstShow(anchorFirst, localCaret=false) {
    // CN 2.4.2.0 creates a hidden movie. The stock anchor callback queues an ENTER_FRAME;
    // OnEnterRepositionWindow consumes it once the stock list has been populated.
    let queued = false, placements = 0, anchor;
    const env = {stage:{stageWidth:640,scaleX:1},isCandListOpen:false,candListHeight:0,
        list_mc:{visible:false,numChildren:1,graphics:{},getChildByName:()=>({visible:true,
            ID:{width:10,height:14,setTextFormat(){}},Value:{text:'你',width:20,height:14,setTextFormat(){}},
            bkGround_mc:{},RowNumberBackground_mc:{}})},TextFieldAutoSize:{LEFT:'left'},rowFormat:{},
        CandidateSkin:{rowHeight:n=>n,paint(){}},stock:{RepositionCandWindow(x){queued=true;anchor=x;}}};
    env.OnEnterRepositionWindow=()=>{if(env.isCandListOpen){queued=false;position(env,anchor,96,0,78,640,400);}};
    const move=method('RepositionCandWindow',['x','bottom','height']);
    const request=x=>move(env,x,96,18);
    const input={numLines:1,scrollH:0,length:1,caretIndex:0,getCharBoundaries:()=>({left:2,right:14,isEmpty:()=>false}),
        localToGlobal:p=>({x:p.x+105,y:p.y+40}),getBounds:()=>({left:105,right:210,top:40,bottom:60,width:105,height:20})};
    Object.assign(env,{focusedInput:()=>localCaret?input:null,inputWindow_mc:null,Point:class{constructor(x,y){this.x=x;this.y=y;}},
        globalToLocal:p=>p,stageToList:(x,y)=>({x,y}),includesCaret:(b,x,y)=>x>=b.left&&x<=b.right&&y>=b.top&&y<=b.bottom});
    Object.assign(env.stage,{stageHeight:400,scaleY:1});
    env.stock.RepositionWindow=(x,bottom)=>{env.list_mc.x=x;env.list_mc.y=bottom+5;env.list_mc.visible=true;placements++;return false;};
    const local=method('placeAtField',[]);
    env.placeAtField=()=>local(env);
    let x,writes=0;
    Object.defineProperty(env.list_mc,'x',{get:()=>x,set:n=>{x=n;writes++;}});
    if(anchorFirst){request(20);request(40);render(env,0);}else{
        render(env,0);
        assert.equal(env.list_mc.visible,localCaret,'rows show immediately when the caret is readable');
        request(40);
    }
    assert.ok(env.list_mc.visible);
    assert.equal(queued,false);
    assert.equal(x,localCaret?107:40);
    request(70);
    assert.equal(writes,1,'late host coordinates must not move a stationary local caret');
    if(localCaret){
        assert.equal(placements,0);assert.equal(queued,false);
        input.caretIndex=1;request(80);assert.equal(x,119,'follow the actual caret');
        input.scrollH=7;request(90);assert.equal(queued,true,'scrolled field uses stock scheduling');
    }
    env.OnEnterRepositionWindow();assert.equal(x,localCaret?90:70);
    if(localCaret){
        request(95);input.scrollH=0;env.OnEnterRepositionWindow();
        assert.equal(x,119,'recheck the caret before consuming an already queued host anchor');
    }
}
for(const first of [true,false])for(const readable of [true,false])replayFirstShow(first,readable);
const battle=replay('battle'), lobby=replay('lobby');
assert.deepEqual(battle,lobby);
assert.equal(battle.formats,10,'only initialize each of the five pairs of labels');
assert.equal(battle.wraps,1,'a stable long row must not toggle wrapping on each refresh');
