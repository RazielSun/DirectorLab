import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';
import { diagnosticLines, GraphDump } from '../src/cli';
import { buildDialogueGraph, buildPathsPanel } from '../src/dialogueGraph';
import { GraphModel, GraphNode, NodeLangDump } from '../src/nodelangApi';

// Fixtures are real tool output: `dirlab dump --json` and `nodelang <file> --messages` on the .dlg.ng beside them.
const fixtures = join(__dirname, '..', '..', 'test', 'fixtures');
const load = (name: string) => buildDialogueGraph(
	JSON.parse(readFileSync(join(fixtures, `${name}.dirlab.json`), 'utf8')) as GraphDump,
	JSON.parse(readFileSync(join(fixtures, `${name}.nodelang.json`), 'utf8')) as NodeLangDump,
	name,
);
const all = (nodes: GraphNode[]): GraphNode[] => nodes.flatMap((node) => [node, ...all(node.children)]);
const edges = (model: GraphModel) => model.edges.map((edge) => `${edge.source} -> ${edge.target}${edge.label ? ` [${edge.label}]` : ''}`);

test('the file map: triggers feed nodes; options, branches and jumps that leave a node point at the other node', () => {
	const { model, folded } = load('branching');
	assert.deepEqual(model.nodes.filter((n) => n.kind === 'block').map((n) => n.id), ['keep_brief', 'support_check', 'gate_push', 'support_arrives', 'support_bark']);
	assert.deepEqual(folded, ['keep_brief', 'support_check', 'gate_push', 'support_arrives', 'support_bark'], 'the map is shown first');
	const list = edges(model);
	assert.ok(list.includes('trigger:Fort.KeepEntered -> keep_brief'));
	assert.ok(list.includes('trigger:Squad.OrderAck -> support_bark'));
	assert.ok(list.includes('keep_brief/s1 -> gate_push [Push to the gate.]'), 'an option that only jumps lands on the node');
	assert.ok(list.includes('keep_brief/s1 -> support_check [Ask for support.]'));
	assert.ok(list.includes('support_check/s13 -> support_arrives [jump support_arrives]'));
	const brief = model.nodes.find((n) => n.id === 'keep_brief')!;
	assert.ok(brief.rows.includes('category: story') && brief.rows.includes('4 paths'), 'headers and the path count');
});

test('a node\'s flow: beats of lines, a choice, an if with true / false, a random pick', () => {
	const { model } = load('branching');
	const boxes = all(model.nodes);
	const label = (id: string) => boxes.find((n) => n.id === id)?.label;
	assert.equal(label('keep_brief/s0'), 'commander: The keep is ours. What now?');
	assert.equal(label('keep_brief/s1'), 'choice');
	assert.equal(label('support_check/s10'), 'if $player_in_combat');
	assert.equal(label('support_bark/s22'), 'random');
	const list = edges(model);
	assert.ok(list.includes('keep_brief/s1 -> keep_brief/s2 [Hold the keep.]'));
	assert.ok(list.includes('keep_brief/s2 -> keep_brief/s8'), 'an option body rejoins the node');
	assert.ok(list.includes('support_check/s10 -> support_check/s11 [true]'));
	assert.ok(list.includes('support_check/s10 -> support_check/s13 [false]'));
	assert.deepEqual(list.filter((e) => e.startsWith('support_bark/s22 ')).length, 3, 'one arrow per variant');
	const gate = boxes.find((n) => n.id === 'gate_push/s16')!;
	assert.equal(gate.label, '<<event Fort.GatePush>>');
	assert.deepEqual(gate.rows, ['commander: Moving to the gate.'], 'a beat keeps its lines in order');
	assert.ok(!boxes.some((n) => n.label === '(no lines)'), 'jump-only and end-only steps make no box');
	for (const node of boxes.filter((n) => n.id.includes('/s'))) assert.ok(node.line > 0 && node.endLine >= node.line, `${node.id} has a line`);
});

test('callouts: every node has its trigger, a random node has its variants', () => {
	const { model } = load('barks');
	const blocks = model.nodes.filter((n) => n.kind === 'block');
	assert.equal(blocks.length, 3);
	const triggers = model.nodes.filter((n) => n.kind === 'input').map((n) => n.label);
	assert.ok(triggers.includes('Harbour.Open') && triggers.includes('Weather.Rain'));
	assert.ok(edges(model).includes('trigger:Weather.Rain -> rain_starts'));
	assert.equal(model.edges.filter((e) => e.source === 'rain_starts/s2').length, 2, 'two variants');
});

test('dirlab diagnostics lines become graph errors', () => {
	const out = '{"code":"DL1","severity":"error","line":15,"message":"unknown name"}\nnot json\n{"severity":"warning","line":2,"message":"w"}\n';
	assert.deepEqual(diagnosticLines(out), [{ line: 15, message: 'unknown name' }]);
});

test('the paths panel: one section per node, decisions as headlines, lines clickable, never-reached lines last', () => {
	const dump = JSON.parse(readFileSync(join(fixtures, 'branching.dirlab.json'), 'utf8')) as GraphDump;
	const panel = buildPathsPanel(dump);
	assert.equal(panel.title, 'Paths');
	const brief = panel.sections.find((s) => s.title === 'keep_brief')!;
	assert.equal(brief.node, 'keep_brief');
	assert.equal(brief.note, '4 paths');
	const heads = brief.items.filter((i) => i.kind !== 'detail').map((i) => i.text);
	assert.deepEqual(heads, [
		"1. option 1 'Hold the keep.'",
		"2. option 2 'Push to the gate.' · event Fort.GatePush side=north",
		"3. option 3 'Ask for support.' · $player_in_combat is true",
		"4. option 3 'Ask for support.' · $player_in_combat is false",
	]);
	const detail = brief.items.find((i) => i.kind === 'detail' && i.text === 'commander: Good. Dig in.')!;
	assert.equal(detail.line, 6, 'a line jumps to its source line');
	assert.ok(!panel.sections.some((s) => s.title === 'Never reached'), 'every fixture line is reachable from some node');
	const orphan: GraphDump = { ...dump, lines: [...dump.lines, { id: 'zz', speaker: 'x', text: 'lost', option: false, line: 99 }], paths: dump.paths.map((p) => ({ ...p, unreached: [...p.unreached, 'zz'] })) };
	const lost = buildPathsPanel(orphan).sections.at(-1)!;
	assert.equal(lost.title, 'Never reached');
	assert.deepEqual(lost.items, [{ text: 'x: lost', line: 99, kind: 'warning' }]);
});

test('an option line reads as an arrow, never as a speaker', () => {
	const panel = buildPathsPanel(JSON.parse(readFileSync(join(fixtures, 'branching.dirlab.json'), 'utf8')) as GraphDump);
	const texts = panel.sections.flatMap((s) => s.items.map((i) => i.text));
	assert.ok(texts.includes('→ Hold the keep.'));
	assert.ok(!texts.some((t) => t.startsWith('None:')));
});
