import test from 'node:test';
import assert from 'node:assert/strict';
import {stepStates,canContinue,adjacentStep} from '../wizard.js';

test('steps require readback or explicit confirmation; errors never turn green', () => {
  const device = {setupOpen:true,wifiConnected:true,accountSaved:true,machineSerial:'synthetic',cloudReadiness:'warming',pairing:{phase:'accepting'}};
  const session = {connected:true,featuresSaved:true};
  assert.equal(canContinue('account',device,session),false);
  assert.equal(canContinue('pairing',device,session),false);
  device.cloudReadiness='ready'; device.pairing.phase='paired';
  assert.equal(canContinue('account',device,session),true);
  assert.equal(canContinue('pairing',device,session),true);
  assert.equal(canContinue('logs',device,session),false);
  session.logsVerified=true;
  assert.equal(canContinue('logs',device,session),true);
  session.feedback={logs:{kind:'error',detail:'download failed'}};
  assert.equal(canContinue('logs',device,session),false);
  assert.equal(stepStates(device,{...session,waitingWifi:true}).wifi.kind,'pending');
  for (const flag of [{connected:false},{siteAllowed:false},{busy:true}]) assert.equal(canContinue('pairing',device,{...session,...flag}),false);
  assert.equal(canContinue('pairing',{...device,setupOpen:false},session),false);
});
test('no grinder skips pairing and logs; optional logs and sound require an explicit choice', () => {
  const device = {setupOpen:true,features:{hasScale:false,grinderEnabled:false}};
  const session = {connected:true,featuresSaved:true};
  assert.equal(stepStates(device,session).pairing.kind,'skipped');
  assert.equal(adjacentStep(4,1,device,session),7);
  assert.equal(adjacentStep(7,-1,device,session),4);
  assert.equal(canContinue('sound',device,session),false);
  assert.equal(canContinue('sound',device,{...session,soundConfirmed:true}),true);
  assert.notEqual(stepStates(device,{...session,featuresSaved:false}).pairing.kind,'skipped');
  device.features.grinderEnabled=true;
  assert.equal(stepStates(device,{...session,logsSkipped:true}).logs.kind,'skipped');
  for (const phase of ['holding','quiet','checking','verifying']) assert.equal(stepStates({...device,pairing:{phase}},session).pairing.kind,'pending');
});
