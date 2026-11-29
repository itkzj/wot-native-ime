// Replay the production AS3 methods with measured display-list operations, without a game client.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const source = fs.readFileSync(path.join(__dirname, '..', 'CandidatePanel.as'), 'utf8');
let fields = 0, writes = 0;
const rows = [], paints = [];
class TextField {
    constructor() { fields++; }
    get text() { return this.caption; }
    set text(value) { this.caption = value; writes++; }
    get textHeight() { return 17; }
    get width() { return this.wordWrap ? this.wrapWidth : this.text.length * 8 + 4; }
    set width(value) { this.wrapWidth = value; }
    get height() { return this.wordWrap ? 36 : 18; }
}
const panel = {
    scrollRect: null, Rectangle: class { constructor(x,y,width,height) { Object.assign(this,{x,y,width,height}); } }, TextField, TextFieldAutoSize: {LEFT: 'left'},
    CandidateSkin: {format: () => ({}), rowHeight: h => Math.max(22, h), paint: (_, ...args) => paints.push(args)},
    graphics: {lineStyle() {}, beginFill() {}, drawRect() {}, endFill() {}},
    labels: null, preedit: '', selectedIndex: -1, layoutLimit: NaN, panelWidth: NaN, panelHeight: NaN,
    separatorY: NaN, highlightHeight: NaN, highlightY: NaN, x: 0, y: 0, scaleX: 1, scaleY: 1,
    get numChildren() { return rows.length; }, getChildAt: i => rows[i],
    addChild: row => rows.push(row), removeChildAt: i => rows.splice(i, 1),
    parent: {
        numChildren: 2, top: null, raises: 0,
        getChildIndex(child) { return child === this.top ? 1 : 0; },
        getChildAt(index) { assert.equal(index, 1); return this.top; },
        setChildIndex(child, index) { assert.equal(index, 1); this.top = child; this.raises++; },
    },
};
let transformWrites = 0;
for (const key of ['x', 'y', 'scaleX', 'scaleY']) {
    let value = panel[key];
    Object.defineProperty(panel, key, {
        get() { return value; }, set(next) { value = next; transformWrites++; },
    });
}
for (const method of ['layout', 'layoutStrip', 'paint', 'position', 'showPage']) {
    const signature = `function ${method}(`;
    const start = source.indexOf(signature);
    assert.notEqual(start, -1, `Missing production method ${method}`);
    const args = source.slice(start + signature.length, source.indexOf(')', start)).replace(/:\w+/g, '');
    const body = source.slice(source.indexOf('{', start) + 1, source.indexOf('\n        }', start))
        .replace(/(\w+):(Number|Boolean|String|int|TextField)\b/g, '$1').replace(/ as TextField/g, '');
    panel[method] = new Function('panel', args, 'with (panel) {' + body + '}').bind(panel, panel);
}
const labels = Array.from({length: 9}, (_, i) => '词' + i);
const screen = {width: 800, height: 600}, caret = {left: 755, top: 400, bottom: 420};
for (let i = 0; i < 240; ++i) {
    panel.showPage(labels, 0, 'py' + i, screen, caret);
    assert.equal(rows[0].text, 'py' + i);
    assert.equal(rows[9].text, '9. 词8');
}
assert.equal(fields, 10);
assert.equal(writes, 249);
assert.deepEqual(paints, [[100, 226, 25, 22]]);
assert.equal(panel.x, 700);
assert.equal(panel.y, 170);
assert.equal(transformWrites, 2, 'stable geometry only writes the initial x and y');
assert.equal(panel.parent.raises, 1);
panel.parent.top = {};
panel.position(screen, caret);
assert.equal(panel.parent.top, panel);
assert.equal(panel.parent.raises, 2);
panel.showPage(['甲', '乙'], 1, '', screen, caret);
assert.deepEqual(rows.map(row => row.text), ['1. 甲', '2. 乙']);
assert.deepEqual(paints.at(-1), [100, 50, 25, 22]);
panel.showPage([], -1, 'a'.repeat(40), screen, caret);
panel.position({width: 100, height: 80}, caret);
assert.equal(rows.length, 1);
assert.equal(rows[0].wordWrap, true);
assert.deepEqual(paints.at(-1), [92, 42, 0, 0]);
panel.position(screen, caret);
assert.equal(rows[0].wordWrap, false);
panel.position({width: 40, height: 10}, {left: 0, top: 0, bottom: 0});
assert.ok(panel.scaleX < 1 && panel.scaleX === panel.scaleY);
panel.position(screen, {left: 10, top: 40, bottom: 60});
assert.deepEqual([panel.x, panel.y, panel.scaleX, panel.scaleY], [10, 64, 1, 1]);
console.log('Candidate panel replay passed: 240 updates, 10 fields, 249 text writes, 1 paint, 2 transform writes at fixed geometry');

const docked = {left: 195, top: 75, bottom: 83};
const edge = {width: 200, height: 100};
const beforeStrip = paints.length;
for (let i = 0; i < 240; ++i) {
    panel.showPage(labels, 8, 'py' + i, edge, docked, true);
    assert.deepEqual([panel.x, panel.y, panel.scaleY, panel.scrollRect.width, panel.scrollRect.height], [0, 83, 1, 200, 17]);
    assert.ok(rows.at(-1).x >= 0 && rows.at(-1).x + rows.at(-1).width <= panel.panelWidth);
}
const stripPaints = paints.slice(beforeStrip);
assert.ok(stripPaints.length > 0 && stripPaints.length <= 240);
assert.ok(stripPaints.every(([width, height]) => width === 200 && height === 17), 'only paint the visible strip');
panel.showPage(labels, 8, 'py239', screen, caret);
assert.equal(panel.scrollRect, null);
assert.deepEqual(paints.at(-1), [100, 226, 201, 22]);
console.log(`Docked candidate replay passed: 240 updates, ${stripPaints.length} strip paints, selected word visible at the lower right`);

if (process.argv[2]) {
    const bridge=fs.readFileSync(path.join(__dirname, '..', 'NativeImeBridge.as'),'utf8');
    const body=bridge.split('private function platoonAnchor(')[1].split('):Rectangle {')[1].split('\n        }')[0]
        .replace('for each (var n:* in bounds)','for (const n of bounds)').replace('n is Number',"typeof n === 'number'");
    const anchor=new Function('screen','bounds','Rectangle','battle','bridgeDetached',body);
    const seen=new Set();
    for (const {r,screen,position,scale,winBottom,room} of JSON.parse(process.argv[2])) {
        const viewport={width:screen.width/scale,height:screen.height/scale};
        const field=anchor(viewport,r,class { constructor(x,y,w,h){Object.assign(this,{left:x,top:y,right:x+w,bottom:y+h})} },false,false);
        assert.ok(Math.abs(field.bottom*scale-position[3])<0.3);
        for (const items of [[],['词一','词二'],Array(9).fill('候选'),Array(16).fill('候选内容很长'.repeat(6))]) {
            const selected=items.length-1;
            panel.showPage(items,selected,'qqqq',viewport,field,true);
            assert.ok(panel.y>=field.bottom-1e-8 && panel.y+panel.panelHeight*panel.scaleY<=viewport.height+1e-8);
            assert.equal(rows.length,items.length+1);
            assert.ok(panel.x>=0 && panel.x+panel.panelWidth*panel.scaleX<=viewport.width+1e-8);
            if (room) {
                assert.ok(!panel.scrollRect && panel.scaleY===1 && rows.at(-1).y+rows.at(-1).height<=panel.panelHeight);
                assert.ok((panel.y+panel.panelHeight)*scale>winBottom, 'full page crosses clipped chat boundary');
            } else {
                assert.ok(panel.scrollRect && rows.at(-1).x>=0 && rows.at(-1).x<panel.panelWidth);
                assert.ok(14*panel.scaleY>=13.8,'compact candidate remains at a readable size');
            }
            const key=scale+'x '+(room?'floating':'docked');
            if (!seen.has(key) && items.length===9) {
                console.log(key+': fieldBottom='+position[3]+', available='+(screen.height-position[3])+', font='+(14*scale*panel.scaleY).toFixed(2)+'px, page='+ (panel.panelHeight*scale*panel.scaleY).toFixed(2)+'px');
                seen.add(key);
            }
        }
    }
}
