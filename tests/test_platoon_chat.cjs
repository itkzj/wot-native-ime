// Run: node tests/test_platoon_chat.cjs <gui-part2.pkg> <chromium executable>
const assert = require('node:assert/strict');
const {execFileSync} = require('node:child_process');
const fs = require('node:fs');
const path = require('node:path');
const {pathToFileURL} = require('node:url');
const [pkg, browser] = process.argv.slice(2);
const dir = fs.mkdtempSync(path.join(__dirname, 'platoon-ime-'));
try {
  const page = path.join(dir, 'chat.html');
  // Use the shipped component and its React/ReactDOM, replacing only game services and decorations.
  const extract = `import sys,zipfile,pathlib,re
from patch_platoon import CHAT_PATH,patch_chat
out=pathlib.Path(sys.argv[3]).parent
p=pathlib.Path(sys.argv[1]); chat=zipfile.ZipFile(p)
b=patch_chat(chat.read(CHAT_PATH)).decode(); h=chat.read(CHAT_PATH[:-2]+'html').decode()
host=CHAT_PATH.split('subViews/')[0]+'MembersWindow/MembersWindow.css'
for f in p.parent.glob('gui*.pkg'):
    with zipfile.ZipFile(f) as z:
        if host in z.namelist():
            (out/'MembersWindow.css').write_bytes(z.read(host)); break
js=b[b.index('function mountPlatoonIme('):b.index('var __webpack_modules__')]
component=b.split('nt=(0,De.Pi)(',1)[1].split(');engine.whenReady',1)[0]
pathlib.Path(sys.argv[2]).write_text(h.split('</script><link')[0]+'</script><body><div id="window"><div id="members"></div><div id="root"></div></div><script>'+js+'</script>',encoding='utf8')
(out/'component').write_text(component,encoding='utf8')
(out/'controls').write_text('e=>({send:'+b.split('e=>({send:',1)[1].split(')),tt=et',1)[0]+')',encoding='utf8')
(out/'Chat.css').write_bytes(chat.read(CHAT_PATH[:-2]+'css'))
(out/'classes').write_text('const Me="Chat_base_'+b.split(',Me="Chat_base_',1)[1].split(',He=',1)[0]+';',encoding='utf8')`;
  execFileSync('python', ['-B','-c',extract,pkg,page,path.join(dir,'component')], {cwd:path.dirname(__dirname)});
  const controlsSource = fs.readFileSync(path.join(dir,'controls'),'utf8');
  const component = fs.readFileSync(path.join(dir,'component'),'utf8');
  const sheet=fs.readFileSync(path.join(dir,'Chat.css'),'utf8');
  const classes=fs.readFileSync(path.join(dir,'classes'),'utf8');
  fs.appendFileSync(page, `<style>
${sheet}
${fs.readFileSync(path.join(dir,'MembersWindow.css'),'utf8')}
*{box-sizing:border-box} html{font-size:1px} body{margin:0} #window{position:fixed;bottom:0;left:0;overflow:hidden} #root{overflow:hidden}
</style><script>
const host=document.getElementById('window');
host.className='App_base_cb80c App_base__isHorizontal_d22b0';
document.getElementById('members').className='App_platoon_ee8e8';
document.getElementById('root').className='SubView_base_aaf70 App_chatContainer_a7820';
const failures=[];window.onerror=(msg)=>{document.body.append('ERROR '+msg)};
const l=React,c=()=>React, q=()=>({}), F=()=>{}, _='button', E={},m={},ge='span',Se=()=>'', $e=()=>null;
${classes}
const R={views:{lobby:{platoon:{subViews:{Chat:()=>128}}}},strings:{platoon:{members:{chat:{chatName:()=>'',sendMessage:{header:()=>'',body:()=>''}}}}}};
const sent=[],events=[],listeners=new Map();let clear=false,cleared=0,state='',enabled=true;
const history=Array.from({length:6},(_,key)=>({value:{key,text:'组队消息 '+key}}));
const ce={Vertical:{Area:{Default:({children})=>children}}}, Je=Object.assign, Qe=({text})=>React.createElement('div',null,text);
const model={messages:{get:()=>history},headerExtraInfo:{get:()=>({})},canClearInput:{get:()=>clear}};
const externalModel={readByPath:k=>k==='onWotImeInput'?(enabled?e=>events.push(JSON.parse(e.data)):undefined):state,subscribe:(fn,k)=>{listeners.set(1,{fn,k});fn(k?state:{wotImeState:state});return 1},unsubscribe:(k,rootId)=>{if(rootId===128)listeners.delete(k)}};
externalModel.createCallback=(convert,path)=>value=>{expect(path==='onSend','chat model send command');const payload=convert(value);expect(Object.keys(payload).join()==='message','chat model payload');sent.push(payload.message)};externalModel.createCallbackNoArgs=path=>()=>{expect(path==='onInputCleared','chat model clear command');cleared++};const controls=(${controlsSource})({externalModel});const ut=()=>({model,controls,externalModel});
const callbacks={};let showing=1, originX=100,originY=0,bottomRoom=0;const engine={on:(k,f)=>callbacks[k]=f,off:k=>delete callbacks[k]};const viewEnv={getViewGlobalPositionRem:()=>({x:originX,y:originY}),remToPx:v=>v*2,getViewSizePx:()=>({width:innerWidth,height:innerHeight}),getClientSizePx:()=>({width:1920,height:innerHeight+bottomRoom}),isFocused:()=>false,getShowingStatus:()=>showing};
const Chat=(${component});const root=document.getElementById('root');const render=()=>ReactDOM.render(React.createElement(Chat),root);function expect(ok,msg){if(!ok)throw Error(msg)}
render();const field=document.querySelector('input');expect(field.parentElement.children.length===2 && field.parentElement.querySelectorAll('button').length===1,'stock input row has only field and send control');field.dispatchEvent(new FocusEvent('focusin',{bubbles:true}));expect(document.activeElement!==field && events.at(-1)?.type==='snapshot','field focusin offers snapshot: '+JSON.stringify(field.getBoundingClientRect())+' viewport '+[innerWidth,innerHeight]);field.dispatchEvent(new FocusEvent('focusout',{bubbles:true}));expect(events.at(-1)?.type==='blur','focusout releases the field');field.focus();expect(events.at(-1)?.type==='snapshot','natural focus offers snapshot');field.value='你好';field.dispatchEvent(new Event('input',{bubbles:true}));const key=t=>field.dispatchEvent(new KeyboardEvent(t,{key:'Enter',bubbles:true}));const compose=t=>field.dispatchEvent(new CompositionEvent(t,{bubbles:true}));compose('compositionstart');expect(events.at(-1).type==='blur','DOM composition releases native');key('keydown');compose('compositionend');key('keyup');expect(!sent.length,'candidate Enter sent chat');key('keydown');key('keyup');expect(sent.join('')==='你好','ordinary Enter sends latest DOM draft');
const push=obj=>{state=JSON.stringify(obj);const sub=listeners.get(1);if(sub.k===undefined)sub.fn({wotImeState:state});};const snap=()=>events[events.length-1];const input=()=>field.dispatchEvent(new Event('input',{bubbles:true}));const status=()=>document.querySelector('[role=status]');
expect(snap().type==='snapshot' && snap().rev===1 && snap().rects.length===8,'initial normalized snapshot');const box=field.getBoundingClientRect();expect(snap().rects[4]===Math.round((200+box.left)*10000/1920),'view offset');
const claim=route=>push({session:snap().session,route,commit:null,candidates:null});
claim('bridge');expect(snap().route==='bridge' && snap().rects[5]===Math.round(field.getBoundingClientRect().top*10000/innerHeight) && field.getBoundingClientRect().top===box.top,'bridge must keep the stock field top: expected '+box.top+' actual '+field.getBoundingClientRect().top);
push({session:snap().session,route:'bridge',commit:{id:1,rev:snap().rev,before:{text:field.value,start:field.selectionStart,end:field.selectionEnd,leading:false},text:'你',start:1,end:1,leading:false}});expect(field.value==='你'&&snap().type==='ack'&&snap().ok,'root notification must write the selected Han character and acknowledge it');field.dispatchEvent(new KeyboardEvent('keyup',{keyCode:13,bubbles:true}));expect(sent.length===2&&sent.at(-1)==='你','stock Enter keyup sends committed Han draft exactly once');field.blur();field.focus();
claim('bridge');
field.value='A😀B';field.setSelectionRange(1,3,'backward');input();let old=snap();expect(old.start===1&&old.end===3&&old.leading,'UTF16 reversed selection');
const cmd=(rev,id,text,start,end,leading=false)=>{const {text:beforeText,start:a,end:b,leading:back}=events.findLast(e=>e.session===old.session&&e.rev===rev);return {rev,id,text,start,end,leading,before:{text:beforeText,start:a,end:b,leading:back}}};const publish=(commit,candidates)=>push({session:old.session,route:'bridge',commit,candidates});
document.documentElement.style.fontSize='1px';
const beforeConfirm=sent.length;const candidate={rev:old.rev,selected:0,composition:'ni',items:['<b>你</b>','呢']};
const anchors=[];
for (const [layout,height,width] of [['App_base__isHorizontal_d22b0',426,784],['App_base__isVertical_e4ed3',528,680],['App_base__isExtendedVertical_ced66',668,680]]) {
    host.className='App_base_cb80c '+layout;
    for (const scale of [1,2]) {
        document.documentElement.style.fontSize=scale+'px';
        const history=field.parentElement.previousElementSibling;
        for (const room of [0,800*scale]) {
            bottomRoom=room; originY=room?23:0;
            claim(null);
            const stock=field.getBoundingClientRect(), log=history.getBoundingClientRect(), win=host.getBoundingClientRect();
            expect(win.width===width*scale && win.height===height*scale && log.bottom<=stock.top,'stock chat shape');
            claim('bridge');publish(null,{...candidate,rev:snap().rev});
            expect(!status() && field.getBoundingClientRect().top===stock.top && history.getBoundingClientRect().bottom===log.bottom,'screen candidates leave the chat surface and geometry untouched');
            const r=snap().rects.slice(4), screen=viewEnv.getClientSizePx();
            const position=[stock.left+originX*2,stock.top+originY*2,stock.right+originX*2,stock.bottom+originY*2];
            const expected=position.map((v,i)=>Math.round(v*10000/(i%2?screen.height:screen.width)));
            expect(JSON.stringify(r)===JSON.stringify(expected),'client-relative anchor incorporates view offset and scale');
            anchors.push({r,screen,position,scale,winBottom:win.bottom+originY*2,room});
        }
    }
}
document.body.setAttribute('data-ime-anchors',encodeURIComponent(JSON.stringify(anchors)));
host.className='App_base_cb80c App_base__isHorizontal_d22b0'; document.documentElement.style.fontSize='1px';
bottomRoom=originY=0;callbacks.clientResized();old=snap();candidate.rev=old.rev;publish(null,candidate);key('keydown');
const first=cmd(old.rev,1,'A你B',1,2,true);
callbacks.clientResized();
expect(!status() && snap().rev===old.rev && snap().rects[5]===Math.round(field.getBoundingClientRect().top*10000/innerHeight),'page changes preserve the reported anchor');
const anchorRev=snap().rev;
callbacks.clientResized();expect(snap().rev===anchorRev && !status(),'unchanged anchor does not publish again');
const ruler=document.querySelector('body > span');
const measured=new MutationObserver(()=>{});
measured.observe(ruler,{childList:true,characterData:true,subtree:true});
for (let i=0;i<64;i++) callbacks.clientResized();
const textWrites=measured.takeRecords().length;
measured.disconnect();
document.body.setAttribute('data-caret-text-writes',textWrites);
field.style.marginRight='12rem';callbacks.clientResized();expect(snap().rev>anchorRev,'geometry snapshot');publish(first,candidate);
expect(snap().rects[5]===Math.round(field.getBoundingClientRect().top*10000/innerHeight) && field.getBoundingClientRect().top===box.top,'commit ACK keeps the stock input position');
expect(snap().type==='ack'&&snap().ok&&field.value==='A你B'&&field.selectionDirection==='backward'&&!status(),'commit and late candidates');key('keyup');expect(sent.length===beforeConfirm,'candidate confirmation did not send');
let n=events.length;publish(first,candidate);expect(events.length===n&&!status(),'duplicate update ignored');const follow=cmd(snap().rev,2,'A你好B',3,3);publish(follow,null);expect(field.value==='A你好B'&&snap().ok,'pending commit rebased on acknowledgement');
const newest={rev:snap().rev,items:['当前'],composition:'',selected:0};publish(follow,newest);publish(follow,candidate);key('keydown');key('keyup');expect(sent.length===beforeConfirm,'stale candidates cannot clear current confirmation guard');publish(null,null);
const confirmedDraft=field.value;
for (const refocus of [false,true]) {
    claim('bridge');
    const page=refocus ? {private:true,items:[],composition:''} : candidate;
    push({session:snap().session,route:'bridge',candidates:{...page,rev:snap().rev}});
    key('keydown');
    if (refocus) { field.blur(); field.focus(); } else claim('bridge');
    field.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',repeat:true,bubbles:true}));
    key('keyup');
    expect(sent.length===beforeConfirm,'holding candidate Enter sent chat after '+(refocus?'refocus':'page close'));
}
key('keydown');key('keyup');expect(sent.length===beforeConfirm+1 && sent.at(-1)===confirmedDraft,'next deliberate Enter sends the confirmed draft once');
old=snap();field.value='new draft';field.setSelectionRange(0,1);publish(cmd(old.rev,3,'wrong',1,1),null);expect(!snap().ok&&field.value==='new draft','CAS checks live draft');
const previousRange=field.setSelectionRange;field.setSelectionRange=()=>{throw Error('unsupported range')};publish(cmd(snap().rev,4,'lost',1,2),null);expect(!snap().ok&&field.value==='new draft','failed selection setter restores draft');field.setSelectionRange=undefined;publish(cmd(snap().rev,5,'已上屏',3,3),null);expect(snap().ok&&field.value==='已上屏','end-of-field commit needs no redundant selection setter');field.setSelectionRange=previousRange;field.value='new draft';input();
let replayId=5;
for (const scale of [1,2]) {
    document.documentElement.style.fontSize=scale+'px';
    const sends=sent.length, session=snap().session;
    expect(field.maxLength===255 && snap().maxLength===255,'stock input and bridge agree on the 255 UTF-16 unit limit');
    const prefix='队'.repeat(field.maxLength-2);
    field.value=prefix;
    field.setSelectionRange(prefix.length,prefix.length);
    input();
    const footerTop=field.getBoundingClientRect().top;
    function focused() {
        expect(document.activeElement===field && snap().session===session && !events.some(e=>e.session===session && e.type==='blur'),'same focused field and bridge session');
        expect(sent.length===sends,'candidate, correction and commit keys never send chat');
    }
    function page(composition,items) {
        publish(null,{rev:snap().rev,selected:0,composition,items});
        expect(!status() && field.getBoundingClientRect().top===footerTop,'page leaves stock field and history untouched');
        focused();
    }
    function edit(text,ok) {
        const before=field.value, start=field.selectionStart, end=field.selectionEnd;
        const id=++replayId;
        publish(cmd(snap().rev,id,text,text.length,text.length),null);
        expect(snap().type==='ack' && snap().id===id && snap().ok===ok,'acknowledged expected result at '+text.length+' units');
        expect(field.value===(ok?text:before) && snap().text===field.value && field.selectionStart===(ok?text.length:start) && field.selectionEnd===(ok?text.length:end),'committed draft and caret survive limit checks');
        expect(!status() && field.getBoundingClientRect().top===footerTop,'closing the page restores input geometry');
        focused();
    }
    // Sogou Wubi short-run samples at the JS model boundary. The test supplies
    // candidate states and native commits; the shipped component receives the keys.
    const tops=[field.getBoundingClientRect().top];
    page('qqqq',['金','多多','㸚','凄凄切切']);
    tops.push(field.getBoundingClientRect().top);
    edit(prefix+'金',true);
    tops.push(field.getBoundingClientRect().top);
    page('',[]);
    tops.push(field.getBoundingClientRect().top);
    page('q',['我','金','去(fcu)','$_$','钱(qgt)']);
    tops.push(field.getBoundingClientRect().top);
    document.body.setAttribute('data-anchor-'+scale,tops.join(','));
    const zzzz=['重中之重(tkpt)','自作主张(twyx)','走着走着(fufu)','真真正正','做着做着'];
    page('zzzz',zzzz);
    page('zzzzt',[]);
    page('',[]);
    document.activeElement.dispatchEvent(new KeyboardEvent('keydown',{key:'Backspace',bubbles:true}));
    document.activeElement.dispatchEvent(new KeyboardEvent('keyup',{key:'Backspace',bubbles:true}));
    page('zzzz',zzzz);
    expect(field.value===prefix+'金','backspace corrected the code without deleting committed text');
    page('qqqq',['金','多多','㸚','凄凄切切']);
    key('keydown');
    edit(prefix+'金金',true);
    key('keyup');
    focused();
    edit(prefix+'金金住',false);
    field.setSelectionRange(prefix.length,field.value.length);
    input();
    edit(prefix+'金😀',false);
    edit(prefix+'😀',true);
}
claim(null);
for (const scale of [1,2]) {
    document.documentElement.style.fontSize=scale+'px';
    const history=field.parentElement.previousElementSibling;
    const original=field.getBoundingClientRect().top, historyHeight=history.getBoundingClientRect().height;
    const setStock=value=>claim(value?'stock':null);
    const count=sent.length;
    setStock(true);
    expect(document.activeElement===field && !status() && field.getBoundingClientRect().top===original && history.getBoundingClientRect().bottom<=original && history.getBoundingClientRect().height===historyHeight,'stock route keeps original footer and full history');
    const top=field.getBoundingClientRect().top;
    compose('compositionstart');key('keydown');
    expect(snap().type==='blur' && field.getBoundingClientRect().top===top && !status(),'stock composition retains its anchor with the bridge released');
    compose('compositionend');key('keyup');setStock(true);
    expect(sent.length===count && document.activeElement===field && !status(),'stock composition confirmation stays in the field');
    setStock(false);
    expect(field.getBoundingClientRect().top===original,'switching profile restores the footer');
    setStock(true);field.blur();
    expect(field.getBoundingClientRect().top===original,'blur restores stock footer');
    field.focus();
}
field.value='new draft';input();
key('keydown');key('keyup');expect(sent.at(-1)==='new draft','bridge sends live draft');clear=true;render();ReactDOM.flushSync(()=>{});
setTimeout(()=>{expect(field.value===''&&cleared===1,'stock clear acknowledgement');field.blur();expect(snap().type==='blur','field blur releases bridge');field.focus();let second=snap();expect(second.rev===1 && second.session!==old.session,'new focus generation');publish(follow,candidate);expect(!field.value&&!status(),'stale session ignored');showing=2;callbacks['self.onShowingStatusChanged']();expect(snap().type==='blur','hiding releases bridge');n=events.length;input();expect(events.length===n,'hidden field offers no snapshot');showing=1;callbacks['self.onShowingStatusChanged']();expect(snap().type==='snapshot' && snap().session!==second.session,'shown field offers current draft again');ReactDOM.unmountComponentAtNode(root);expect(snap().type==='blur'&&listeners.size===0&&Object.keys(callbacks).length===0,'unmount releases bridge');enabled=false;clear=false;render();const stock=document.querySelector('input');n=events.length;stock.focus();stock.value='stock';stock.dispatchEvent(new Event('input',{bubbles:true}));stock.parentElement.querySelector('button').click();expect(sent.at(-1)==='stock'&&events.length===n,'stock send button works without extension');document.body.append('PLATOON_OK');},20);
</script>`,'utf8');
  const html=execFileSync(browser,['--headless','--window-size=1920,1600','--disable-gpu','--no-first-run','--disable-background-networking',`--user-data-dir=${path.join(dir,'profile')}`,'--virtual-time-budget=1000','--dump-dom',pathToFileURL(page).href],{cwd:dir,encoding:'utf8',maxBuffer:4<<20,stdio:['ignore','pipe','ignore'],timeout:30000});
  assert.ok(html.includes('</script>PLATOON_OK')||html.includes('PLATOON_OK</body>'),html.slice(-800));
  const textWrites=Number(html.match(/data-caret-text-writes="(\d+)"/)[1]);
  console.log('Stable caret measurements, text mutations: '+textWrites+'/64');
  assert.equal(textWrites,0,'unchanged caret prefix must preserve the ruler text node');
  const anchors=decodeURIComponent(html.match(/data-ime-anchors="([^"]+)"/)[1]);
  execFileSync(process.execPath,[path.join(__dirname,'test_candidate_panel.cjs'),anchors],{stdio:'inherit'});
  for (const scale of [1,2]) {
    const tops=html.match(new RegExp('data-anchor-'+scale+'="([\\d.,-]+)"'))[1].split(',').map(Number);
    assert.ok(tops.every(y=>y===tops[0]),'field moved: '+tops);
    console.log(scale+'x field top (before, page, commit, empty, recovered): '+tops.join(', '));
  }
  console.log('Patched client chat browser checks passed');
} finally { fs.rmSync(dir,{recursive:true,force:true,maxRetries:5,retryDelay:100}); }
