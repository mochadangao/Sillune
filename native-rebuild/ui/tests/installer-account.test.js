import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';

const installer=fs.readFileSync(new URL('../../packaging/SilluneSetup.iss',import.meta.url),'utf8');
const cmake=fs.readFileSync(new URL('../../tests/unit/CMakeLists.txt',import.meta.url),'utf8');

test('安装包不再注册 lume:// 登录协议',()=>{
  assert.doesNotMatch(installer,/^Root:\s*HKLM;.*Software\\Classes\\lume/m);
  assert.doesNotMatch(installer,/^ChangesAssociations=yes$/m);
  assert.doesNotMatch(installer,/ValueData:[^\n]*--login-callback/);
});

test('卸载仍只清理属于当前安装目录的旧登录协议',()=>{
  assert.match(installer,/RegQueryStringValue\(RootKey,\s*'Software\\Classes\\lume\\shell\\open\\command',\s*'',\s*ProtocolCommand\)/);
  assert.match(installer,/if CompareText\(ProtocolCommand,\s*ExpectedProtocolCommand\) = 0 then\s+RegDeleteKeyIncludingSubkeys\(RootKey,\s*'Software\\Classes\\lume'\)/);
  assert.ok(installer.includes(`ExpectedProtocolCommand := '"' + ExpandConstant('{app}\\SilluneShell.exe') + '" --login-callback "%1"';`));
  assert.match(installer,/RemoveOwnedLoginProtocol\(HKLM\)/);
  assert.match(installer,/RemoveOwnedLoginProtocol\(HKCU\)/);
});

test('壁纸会话测试显式构建所需的播放器夹具',()=>{
  assert.match(cmake,/add_dependencies\(sillune-wallpaper-session-test\s+sillune-mpv-process-controller-test\)/);
});
