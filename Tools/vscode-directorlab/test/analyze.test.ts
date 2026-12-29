import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';
import { readAnalyze, SharedAnalyze } from '../src/analyze';
import { RunTool } from '../src/cli';

const fixtures = join(__dirname, '..', '..', 'test', 'fixtures');
// Real `dirlab analyze --json` output on branching.dlg.ng.
const recorded = readFileSync(join(fixtures, 'branching.analyze.json'), 'utf8');

test('one analyze gives the check and the graph', () => {
	const result = readAnalyze(recorded, '', 0, 'dirlab');
	assert.equal(result.check.status, 'ok');
	assert.deepEqual(result.check.diagnostics, []);
	assert.ok(result.graph && result.graph.nodes.length === 5);
});

test('a failed compile: diagnostics and no graph; a broken tool is never a pass', () => {
	const failed = readAnalyze('{"schema":"dirlab.analyze/1","diagnostics":[{"code":"DL1","severity":"error","file":"a","line":2,"col":1,"length":0,"message":"bad"}],"graph":null}', '', 1, 'dirlab');
	assert.equal(failed.check.status, 'ok');
	assert.equal(failed.check.diagnostics.length, 1);
	assert.equal(failed.graph, undefined);
	assert.equal(readAnalyze('', '', 'missing', 'dirlab').check.status, 'missing');
	assert.equal(readAnalyze('', 'crash', 2, 'dirlab').check.status, 'failed');
	assert.match(readAnalyze('{"diagnostics":[]}', '', 0, 'dirlab').check.message, /schema/);
	assert.equal(readAnalyze(recorded, 'dirlab: warning: stale environment: x', 0, 'dirlab').check.status, 'stale');
});

test('the check and the graph of one save share one dirlab run; the next save runs again', async () => {
	let runs = 0;
	const runTool: RunTool = async () => {
		runs++;
		return { stdout: recorded, stderr: '', code: 0 };
	};
	const shared = new SharedAnalyze(runTool);
	const [check, graph] = await Promise.all([shared.get('/w/a.dlg.ng', 100, 'dirlab', '/w'), shared.get('/w/a.dlg.ng', 100, 'dirlab', '/w')]);
	assert.equal(runs, 1);
	assert.equal(check, graph);
	await shared.get('/w/a.dlg.ng', 200, 'dirlab', '/w');
	assert.equal(runs, 2);
});
