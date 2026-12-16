import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {models as boardModels, notes, noSound, setupHint} from '../boards.js';
import {available} from '../flash.js';
import vm from 'node:vm';
import {pairingGuide} from '../pairing-guide.js';
import {steps, stepStates, canContinue, adjacentStep} from '../wizard.js';

test('USB checks the selected board and background reads preserve controls and drafts', async () => {
  let poll, reply, closes = 0, buttonChanges = 0, busyChanges = 0;
  const nodes = new Map();
  function node(id) {
    if (nodes.has(id)) return nodes.get(id);
    let disabled = false;
    const n = {id, textContent:'', hidden:false, checked:false, value:'', dataset:{}, options:[],
      get disabled(){return disabled;}, set disabled(value){if (disabled !== !!value) buttonChanges++; disabled=!!value;},
      addEventListener(){}, classList:{toggle(){}}, setAttribute(){}, focus(){}, scrollIntoView(){},
      replaceChildren(){}, add(option){this.options.push(option);},
      querySelector(selector){return node(id + selector);}, closest(){return {dataset:{step:'connect'}};}};
    n.elements = new Proxy({}, {get:(_,key) => node(id + '.' + key)});
    nodes.set(id,n); return n;
  }
  const document = {getElementById:node, querySelector:node, createElement:node,
    querySelectorAll:selector => selector === '.step-panel button' ? [node('connect-button'),node('refresh-button')] : [],
    body:{setAttribute(){busyChanges++;}, removeAttribute(){busyChanges++;}}};
  node('board').value = 'amoled216';
  class Device {
    running = true;
    constructor(callback){this.callback=callback;}
    request(){return new Promise(resolve => reply=resolve);}
    async close(){this.running=false; closes++; this.callback();}
  }
  const source = fs.readFileSync(new URL('../app.js',import.meta.url),'utf8')
    .replace(/^import .*;\n/gm,'').split('async function checkAccess()')[0];
  const context = vm.createContext({document, boardModels, notes, noSound, setupHint, available, navigator:{serial:{}}, Device, pairingGuide, steps, stepStates, canContinue, adjacentStep, setInterval:fn => poll=fn});
  vm.runInContext(source, context);
  const amoled = {board:'lamabuddy-esp32s3-amoled216',build:'synthetic',setupOpen:true,wifiConnected:true,features:{hasScale:false}};
  context.amoled = amoled;
  vm.runInContext('session.siteAllowed=true; render(amoled);', context);
  const status = {...amoled,board:'lamabuddy-esp32s3-lcd4b'};
  context.status = status;
  assert.throws(() => vm.runInContext('render(status)', context), /型号与所选型号不一致/);
  vm.runInContext("session.expectedElf='expected'", context);
  assert.throws(() => vm.runInContext('render(amoled)', context), /启动版本/);
  assert.equal(vm.runInContext('session.connected', context),false);
  vm.runInContext('session.expectedElf=null', context);
  node('board').value = 'lcd4b';
  assert.throws(() => vm.runInContext('render(amoled)', context), /型号与所选型号不一致/);
  vm.runInContext('render(status);', context);
  node('grinder-form.host').value = 'draft-kept';
  buttonChanges = 0; busyChanges = 0;
  const pending = poll();
  assert.equal(buttonChanges,0); assert.equal(busyChanges,0);
  reply({ok:true,data:status}); await pending;
  assert.equal(buttonChanges,0); assert.equal(busyChanges,0);
  assert.equal(node('grinder-form.host').value,'draft-kept');
  const expiry = poll();
  reply({ok:true,data:{...status,setupOpen:false}}); await expiry;
  assert.match(node('message').textContent,/配置窗口已到期/);
  assert.equal(node('next-button').disabled,true);
  const lastPoll = poll();
  const click = node('disconnect-button').onclick();
  assert.equal(closes,0);
  reply({ok:true,data:{...status,setupOpen:false}}); await lastPoll; await click;
  assert.equal(closes,1);
  assert.match(node('message').textContent,/USB 已释放/);
});
