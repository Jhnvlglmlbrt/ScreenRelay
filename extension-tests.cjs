'use strict';
// In-process Chrome and native-messaging fakes. No browser, speaker or microphone.
const assert=require('node:assert/strict');
const fs=require('node:fs');
const vm=require('node:vm');
const crypto=require('node:crypto');
const read=f=>fs.readFileSync('extension/'+f,'utf8');
const manifest=JSON.parse(read('manifest.json'));
const id=crypto.createHash('sha256').update(Buffer.from(manifest.key,'base64')).digest('hex').slice(0,32)
  .replace(/./g,x=>String.fromCharCode(97+parseInt(x,16)));
assert(fs.readFileSync('identity.hpp','utf8').includes('chrome-extension://'+id+'/'));
assert.equal(manifest.manifest_version,3);
assert.equal(manifest.version,'0.4.1');
assert.equal(manifest.commands._execute_action.suggested_key.default,'Ctrl+Shift+Y');
assert.equal(manifest.action.default_popup,undefined);
assert.equal(manifest.host_permissions,undefined);
assert.equal(manifest.content_scripts,undefined);
assert.deepEqual(manifest.permissions.slice().sort(),['activeTab','nativeMessaging','offscreen','system.display','tabCapture']);

function event(){
  const handlers=[];
  return {addListener(f){handlers.push(f)},fire(...args){handlers.forEach(f=>f(...args))}};
}
function ports(name) {
  let open=true;
  const make=()=>({name,onMessage:event(),onDisconnect:event()});
  const ends=[make(),make()];
  for(const [i,p] of ends.entries()){
    p.postMessage=x=>{
      if(!open)throw Error('port closed');
      queueMicrotask(()=>{if(open)ends[1-i].onMessage.fire(x)});
    };
    p.disconnect=()=>{if(open){open=false;queueMicrotask(()=>ends[1-i].onDisconnect.fire())}};
  }
  return ends;
}

let PCM, tap, track, stopped=0, ctx, heard=0, muted=0, activeDoc=false, captureCount=0;
vm.runInNewContext(read('worklet.js'),{
  registerProcessor(name,impl){assert.equal(name,'screenrelay-pcm');PCM=impl},
  AudioWorkletProcessor:class{constructor(){this.port={}}}
});
class Worklet {
  constructor(context,name){
    assert.equal(context,ctx);assert.equal(name,'screenrelay-pcm');
    this.port={postMessage:e=>tap.port.onmessage({data:e}),close(){}};
    tap=new PCM();
    tap.port.postMessage=data=>this.port.onmessage?.({data});
  }
  connect(node){assert.equal(node,ctx.destination)}
  disconnect(){}
}
class Context {
  constructor(opts) {
    ctx=this;
    this.sampleRate=opts.sampleRate;
    this.destination={};
    this.audioWorklet={addModule:async url=>assert.equal(url,'worklet.js')};
  }
  createMediaStreamSource(stream){
    assert.equal(stream.getAudioTracks()[0],track);
    return {connect:node=>{if(node===this.destination)heard++;else assert(node instanceof Worklet)},disconnect:()=>{muted++}};
  }
  async resume(){}
  async close(){}
}
const mediaDevices={async getUserMedia(opts) {
  captureCount++;
  assert.equal(opts.video,false);
  assert.equal(opts.audio.mandatory.chromeMediaSource,'tab');
  assert.equal(opts.audio.mandatory.chromeMediaSourceId,'user-approved-id');
  track={readyState:'live',addEventListener(){},stop(){stopped++}};
  return {getTracks:()=>[track],getAudioTracks:()=>[track],addEventListener(){}};
}};
const pageRuntime={onConnect:event(),getURL:x=>x};
vm.runInNewContext(read('offscreen.js'),{
  chrome:{runtime:pageRuntime},AudioContext:Context,AudioWorkletNode:Worklet,
  navigator:{mediaDevices},window:{addEventListener(){}},btoa
});
let role='SECONDARY', badge='', timer, native, allowReplies=true;
const messages=[];
const audioPackets=()=>messages.filter(m=>m.length===4704);
const tab={id:41,windowId:5,active:true,status:'complete'};
const other={...tab,id:77,active:false};
const playing={id:93,windowId:12,active:true,audible:true,status:'complete',
  url:'https://existing-movie.invalid/watch/123'};
const tabs=new Map([[tab.id,tab],[other.id,other],[playing.id,playing]]);
const requested=[];
const win={id:5,width:1000,height:800,left:50,top:50,focused:false,state:'normal'};
const displays=[{isPrimary:true,bounds:{left:0,top:0,width:1920,height:1080}},
  {isPrimary:false,bounds:{left:-1920,top:0,width:1920,height:1080}}];
const chrome={
  runtime:{
    getContexts:async()=>activeDoc?[{}]:[],
    connectNative(name){
      assert.equal(name,'com.screenrelay.tab');
      const [a,b]=ports('native'); native=b;
      b.onMessage.addListener(m=>{
        assert(typeof m==='string' && (['HELLO','MUTE','POLL'].includes(m) || /^[A-Za-z0-9+/]{4704}$/.test(m)));
        messages.push(m);if(allowReplies)b.postMessage(role);
      });
      return a;
    },
    connect({name}){assert(activeDoc);const [a,b]=ports(name);pageRuntime.onConnect.fire(b);return a}
  },
  offscreen:{async createDocument(opts){assert(!activeDoc);assert.equal(opts.url,'offscreen.html');activeDoc=true},
    async closeDocument(){activeDoc=false}},
  tabCapture:{async getMediaStreamId({targetTabId}){
    assert.equal(tabs.get(targetTabId)?.active,true);
    requested.push(targetTabId);
    return 'user-approved-id';
  }},
  action:{onClicked:event(),async setBadgeText({text}){badge=text},async setBadgeBackgroundColor(){},async setTitle(){}},
  tabs:{onRemoved:event(),onUpdated:event(),onReplaced:event(),onActivated:event(),onDetached:event(),onAttached:event(),
    async get(id){assert(tabs.has(id));return {...tabs.get(id)}}},
  windows:{onBoundsChanged:event(),async get(id){assert.equal(id,win.id);return {...win}}},
  system:{display:{onDisplayChanged:event(),getInfo:async()=>displays}}
};
let now=20;
const worker={chrome,performance:{now:()=>now},setInterval:f=>{timer=f;return 1},clearInterval:()=>{timer=null}};
vm.runInNewContext(read('worker.js'),worker);
const flush=()=>new Promise(resolve=>setImmediate(resolve));
const period=async()=>{now+=180;timer();await flush()};
const render=(size=882,mono=false)=>{
  const channels=[new Float32Array(size).fill(-1)];
  if(!mono)channels.push(new Float32Array(size).fill(1));
  assert.equal(tap.process([channels]),true);
};
const move=async x=>{win.left=x;chrome.windows.onBoundsChanged.fire(win);await flush()};
// The manifest's reserved action command invokes the same event as a toolbar click.
const shortcut=async chosen=>{
  assert.equal(chosen.active,true);
  chrome.action.onClicked.fire({...chosen});await flush();
};
const navigate=async (chosen,status,url)=>{
  const delta=url ? {status,url} : {status};
  Object.assign(chosen,delta);
  chrome.tabs.onUpdated.fire(chosen.id,delta,{...chosen});
  await flush();
};
const activate=async chosen=>{
  for(const t of tabs.values()) if(t.windowId===chosen.windowId)t.active=t.id===chosen.id;
  chrome.tabs.onActivated.fire({windowId:chosen.windowId,tabId:chosen.id});
  await flush();
};
async function alreadyPlayingOnTV(){
  // The movie is already running on the TV. No load or URL-change event.
  role='SECONDARY';
  Object.assign(win,{id:playing.windowId,left:-1300,focused:true,state:'normal'});
  const original={...playing}, prior=audioPackets().length, starts=captureCount;
  const requestCount=requested.length, priorStops=stopped, priorMessages=messages.length;
  const changes=[];
  for(const name of ['create','update','reload','remove','duplicate'])
    chrome.tabs[name]=(...args)=>changes.push([name,...args]);
  chrome.windows.create=(...args)=>changes.push(['window',...args]);
  chrome.windows.onBoundsChanged.fire(win);
  chrome.tabs.onActivated.fire({windowId:playing.windowId,tabId:playing.id});
  chrome.tabs.onUpdated.fire(playing.id,{audible:true},{...playing});
  await flush();
  assert.equal(messages.length,priorMessages);assert.equal(captureCount,starts);
  assert(!activeDoc);assert(!timer);
  await shortcut(playing);
  assert.equal(badge,'LIVE');assert.equal(captureCount,starts+1);
  assert.deepEqual(requested.slice(requestCount),[playing.id]);
  render();await flush();
  assert.equal(audioPackets().length,prior+1);
  assert.equal(Buffer.from(audioPackets().at(-1),'base64').readInt16LE(0),-32768);
  await shortcut(playing);
  assert.equal(badge,'');assert.equal(stopped,priorStops+1);assert(!activeDoc);assert(!timer);
  render();await flush();assert.equal(audioPackets().length,prior+1);
  assert.deepEqual(playing,original);assert.deepEqual(changes,[]);
}
async function test(){
  assert.equal(captureCount,0);assert.equal(messages.length,0);
  chrome.action.onClicked.fire(tab);await flush();
  assert.equal(messages[0],'HELLO');assert.equal(badge,'WAIT');
  assert.equal(captureCount,1);assert.equal(heard,1);
  render();await flush();assert.equal(audioPackets().length,0);
  await move(-500);assert.equal(badge,'WAIT'); // Exact tie
  await move(-1300);assert.equal(badge,'LIVE');
  for(let i=0;i<7;i++)render(128);await flush();
  assert.equal(audioPackets().length,1);
  const first=Buffer.from(audioPackets()[0],'base64');
  assert.equal(first.length,3528);
  assert.equal(first.readInt16LE(0),-32768);assert.equal(first.readInt16LE(2),32767);
  render(400);await move(100);assert.equal(messages.at(-1),'MUTE');
  assert.equal(badge,'WAIT');render();await flush();assert.equal(audioPackets().length,1);
  assert.equal(muted,0);assert.equal(heard,1); // No interruptions for the local viewer
  await move(-1400);render(500,true);await flush();assert.equal(audioPackets().length,1);
  render(382,true);await flush();assert.equal(audioPackets().length,2);
  assert.equal(Buffer.from(audioPackets()[1],'base64').readInt16LE(2),-32768);
  tab.active=false;chrome.tabs.onActivated.fire({windowId:5,tabId:77});await flush();
  assert.equal(badge,'WAIT');tab.active=true;await period();assert.equal(badge,'LIVE');
  win.state='minimized';await period();assert.equal(badge,'WAIT');
  win.state='fullscreen';await period();assert.equal(badge,'LIVE');
  chrome.tabs.onDetached.fire(41);await period();assert.equal(badge,'WAIT');
  win.id=tab.windowId=6;chrome.tabs.onAttached.fire(41,{newWindowId:6});await flush();assert.equal(badge,'LIVE');
  displays.push({...displays[1]});await period();assert.equal(badge,'WAIT');displays.pop();
  role='PAUSED';await period();assert.equal(badge,'WAIT');
  role='SECONDARY';await period();assert.equal(badge,'LIVE');
  assert.equal(heard,1);assert.equal(muted,0);
  allowReplies=false;
  for(let i=0;i<10;i++){render();await flush()}
  assert.equal(audioPackets().length,6);
  now+=700;render();await flush();assert.equal(badge,'WAIT');
  native.disconnect();await flush();assert.equal(badge,'ERR');assert.equal(stopped,1);
  assert(!activeDoc);assert(!timer);
  allowReplies=true;
  other.windowId=tab.windowId;
  win.state='normal';win.left=50;
  await shortcut(tab);assert.equal(badge,'WAIT');
  const stream=track, originalTap=tap, before=audioPackets().length;
  await navigate(tab,'loading','https://movie-one.invalid/watch/1');
  await move(-1410);await period();assert.equal(badge,'WAIT');
  render();await flush();assert.equal(audioPackets().length,before);
  await navigate(tab,'complete');assert.equal(badge,'LIVE');
  render();await flush();assert.equal(audioPackets().length,before+1);
  render(400);

  // A geometry check started before navigation cannot reopen a closed route.
  const normalGet=chrome.windows.get;
  let release;
  chrome.windows.get=()=>new Promise(resolve=>{release=()=>resolve({...win})});
  await period();assert.equal(typeof release,'function');
  await navigate(tab,'loading','https://movie-two.invalid/watch/2');
  assert.equal(messages.at(-1),'MUTE');
  chrome.windows.get=normalGet;release();await flush();
  await activate(other);await period();assert.equal(badge,'WAIT');
  await navigate(other,'complete');await period();assert.equal(badge,'WAIT');
  await navigate(tab,'complete');await period();assert.equal(badge,'WAIT');
  render();await flush();assert.equal(audioPackets().length,before+1);
  await activate(tab);assert.equal(badge,'LIVE');
  render(482);await flush();assert.equal(audioPackets().length,before+1);
  render(400);await flush();assert.equal(audioPackets().length,before+2);
  await move(120);assert.equal(badge,'WAIT');
  await move(-1300);assert.equal(badge,'LIVE');
  assert.equal(stopped,1);assert.equal(track,stream);assert.equal(tap,originalTap);
  assert.equal(heard,2);assert.equal(captureCount,2);assert.deepEqual(requested,[41,41]);

  // Only an explicit second gesture on the other tab can reassign capture.
  await activate(other);assert.equal(badge,'WAIT');
  await shortcut(other);assert.equal(badge,'LIVE');assert.equal(stopped,2);
  assert.deepEqual(requested,[41,41,77]);assert.notEqual(track,stream);
  chrome.tabs.onRemoved.fire(41);await flush();assert.equal(badge,'LIVE');
  await shortcut(other);assert.equal(stopped,3);assert.equal(badge,'');
  assert(!activeDoc);assert(!timer);

  await shortcut(other);await navigate(other,'loading');
  chrome.tabs.onRemoved.fire(77);await flush();
  await navigate(other,'complete');assert(!activeDoc);assert(!timer);assert.equal(stopped,4);
  await shortcut(other);role='STOP';await period();
  assert(!activeDoc);assert(!timer);assert.equal(stopped,5);assert.equal(badge,'');
  await shortcut(other);assert.equal(badge,'ERR');assert(!activeDoc);
  await alreadyPlayingOnTV();
  console.log('Chrome MV3 mock integration passed: already-playing TV tab without navigation, Ctrl+Shift+Y, two films in one tab, reassignment, local audio, PCM, mute, disconnect, teardown');
}
test().catch(error=>{console.error(error);process.exitCode=1});
