#!/usr/bin/env python3
"""Local browser acceptance fixture. No serial port, hardware or vendor requests."""
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
FAKE = '''
const state={board:'lamabuddy-esp32s3-amoled216',build:'synthetic-fixture',setupOpen:true,wifiConnected:true,accountSaved:false,cloudReadiness:'unconfigured',features:{hasScale:false,grinderEnabled:false,feedbackMode:'off'},pairing:{phase:'disabled'},soundVolumePercent:0};
let owner='',quiet=0;
const panel=document.createElement('aside');panel.textContent='合成测试 · 不连接真实设备、串口或厂商云端';
const volume=document.createElement('button');volume.textContent='测试：设备音量设为 80%';volume.onclick=()=>state.soundVolumePercent=80;panel.append(volume);document.body.prepend(panel);
export class Device {
 running=false;
 constructor(disconnect){this.disconnect=disconnect;}
 async connect(){this.running=true;}
 async close(){this.running=false;this.disconnect();}
 async request(cmd,args={}){
  await new Promise(r=>setTimeout(r,120));
  if(cmd==='status'&&state.pairing.phase==='quiet'&&Date.now()>quiet) state.pairing={phase:'asking'};
  if(cmd==='wifi')state.wifiConnected=true;
  if(cmd==='account')state.accountSaved=true;
  if(cmd==='machines')return {ok:true,data:[{serial:'SYNTHETIC',name:'测试咖啡机'}]};
  if(cmd==='machine')Object.assign(state,{machineSerial:args.serial,machineName:'测试咖啡机',cloudReadiness:'ready'});
  if(cmd==='features')state.features=args;
  if(cmd==='grinder')state.pairing={phase:'accepting',pairingCode:17,applicationId:1,host:args.host};
  if(cmd==='pair'&&args.action==='accepted'){state.pairing={phase:'quiet',waitMs:10000};quiet=Date.now()+10000;}
  if(cmd==='pair'&&args.action==='pairing_id')state.pairing={phase:'paired',paired:true};
  if(cmd==='owner'){if(args.password)owner=args.password;state.recipeFollow=args.follow;}
  if(cmd==='logs')return owner==='fixture-owner' ? {ok:true,data:{downloadedBytes:40400}} : {ok:false,error:'ESP_ERR_INVALID_RESPONSE'};
  if(cmd==='steam')state.steam=args;
  if(cmd==='finish')state.setupComplete=true;
  return {ok:true,data:structuredClone(state)};
 }
}
'''
class Handler(SimpleHTTPRequestHandler):
    def __init__(self,*args,**kwargs):super().__init__(*args,directory=ROOT,**kwargs)
    def do_GET(self):
        path=self.path.split('?')[0]
        data=None; content='text/javascript'
        if path=='/serial.js':data=FAKE
        if path=='/_session':data='{"authorized":true}';content='application/json'
        if path=='/release.json':data='{"version":"synthetic-browser-test","boards":{"amoled216":{"installable":false}}}';content='application/json'
        if data is None:return super().do_GET()
        raw=data.encode();self.send_response(200);self.send_header('Content-Type',content);self.send_header('Cache-Control','no-store');self.send_header('Content-Length',str(len(raw)));self.end_headers();self.wfile.write(raw)
    def log_message(self,*args):pass
if __name__=='__main__':ThreadingHTTPServer(('127.0.0.1',8766),Handler).serve_forever()
