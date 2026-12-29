import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';
import { completions, environmentMaybeStale, findJumps, jumpAt, readEnvironment } from '../src/navigation';

const fixtures = join(__dirname, '..', '..', 'test', 'fixtures');
const lines = readFileSync(join(fixtures, 'branching.dlg.ng'), 'utf8').split(/\r?\n/);

test('jumps inside node bodies: every one found, the name\'s columns exact', () => {
	const jumps = findJumps(lines);
	assert.deepEqual(jumps.map((j) => j.target), ['gate_push', 'support_check', 'support_arrives']);
	for (const jump of jumps) assert.equal(lines[jump.line].slice(jump.start, jump.end), jump.target);
	const first = jumps[0];
	assert.equal(jumpAt(lines, first.line, first.start + 2)?.target, 'gate_push');
	assert.equal(jumpAt(lines, first.line, 0), undefined, 'outside the name: no jump');
});

test('completion from an environment dump; a possibly stale dump says so', () => {
	const env = readEnvironment(readFileSync(join(__dirname, '..', '..', 'test', 'fixtures', 'environment.json'), 'utf8'));
	const fresh = completions(env, false);
	assert.ok(fresh.some((c) => c.label === '$harbour_open' && c.detail === 'fact: bool'));
	assert.ok(fresh.some((c) => c.label === 'Weather.Storm' && c.kind === 'enum'));
	assert.ok(fresh.some((c) => c.label === 'within' && c.detail.startsWith('(ref, name, number) -> bool')));
	assert.ok(completions(env, true).every((c) => c.detail.includes('may be stale')));
	assert.equal(environmentMaybeStale(100, [50, 99]), false);
	assert.equal(environmentMaybeStale(100, [101]), true);
	assert.throws(() => readEnvironment('{}'), /facts/);
});
