import assert from 'node:assert/strict';
import { test } from 'node:test';
import { defaultDirlabPath, dirlabCheck, dirlabDump, isDirectorLabFile, readDirlabDump, runDump, RunTool } from '../src/cli';

const dirlab = '/p/dirlab.sh';
const diag = JSON.stringify({ code: 'NL0003', severity: 'error', file: 'a.ng', line: 1, col: 12, length: 1, message: "unexpected character ';'" });

const mock = (stdout: string, code: number | 'missing', stderr = ''): RunTool => async () => ({ stdout, stderr, code });

test('DirectorLab files and their dirlab commands', () => {
	assert.equal(isDirectorLabFile('/w/a.dlg.ng'), true);
	assert.equal(isDirectorLabFile('/w/a.director.ng'), true);
	assert.equal(isDirectorLabFile('/w/a.anim.ng'), false);
	assert.deepEqual(dirlabCheck('/w/a.dlg.ng', dirlab), { command: dirlab, args: ['check', '--json', '/w/a.dlg.ng'] });
	assert.deepEqual(dirlabDump('/w/a.dlg.ng', dirlab), { command: dirlab, args: ['dump', '--json', '/w/a.dlg.ng'] });
});

test('dump returns the tool graph; a compile failure points at the diagnostics', async () => {
	const dump = { schema: 'dirlab.dump/1', file: 'a', name: 'a', variants: [], nodes: [], steps: [], lines: [], options: [], variables: [], facts: [], paths: [] };
	const ok = await runDump('/w/a.dlg.ng', dirlab, '/w', mock(JSON.stringify(dump), 0));
	assert.equal(ok.status, 'ok');
	const failed = await runDump('/w/a.dlg.ng', dirlab, '/w', mock(diag + '\n', 1));
	assert.equal(failed.status, 'failed');
	assert.equal((await runDump('/w/a.dlg.ng', dirlab, '/w', mock('', 'missing'))).status, 'missing');
	assert.equal((await runDump('/w/a.dlg.ng', dirlab, '/w', mock('not json', 0))).status, 'failed');
});

test('the default dirlab is the workspace plugin, else the plugin the extension is linked from', () => {
	const none = () => false;
	assert.match(defaultDirlabPath('/w', '/x/DirectorLab/Tools/vscode-directorlab', none, 'win32'), /dirlab\.ps1$/);
	assert.equal(defaultDirlabPath('/w', '/x/DirectorLab/Tools/vscode-directorlab', none, 'linux'), '/w/Plugins/DirectorLab/Tools/dirlab.sh');
	assert.equal(defaultDirlabPath('/w', '/x/DirectorLab/Tools/vscode-directorlab', () => true, 'linux'), '/w/Plugins/DirectorLab/Tools/dirlab.sh');
	const linked = '/x/DirectorLab/Tools/dirlab.sh';
	assert.equal(defaultDirlabPath('/w', '/x/DirectorLab/Tools/vscode-directorlab', (file) => file === linked, 'linux'), linked);
});

test('a dirlab dump of another schema is refused with a message', () => {
	assert.throws(() => readDirlabDump('{"nodes":[]}'), /schema/);
	assert.throws(() => readDirlabDump('{"schema":"dirlab.dump/1","nodes":[],"steps":[],"lines":[],"options":[],"paths":[]}'), /variants/);
});
