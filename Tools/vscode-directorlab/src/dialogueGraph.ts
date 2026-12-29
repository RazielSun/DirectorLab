// Turns `dirlab dump --json` (the compiled step program) plus NodeLang's dump of the same file (node headers) into the
// NodeLang graph view's model (owner, Q-G6):
// - the file map: one box per trigger, one folded box per dialogue node, arrows trigger -> node and node -> node
//   (jumps, and options or branches that leave the node);
// - unfold a node (▸) to see its flow: beats (runs of lines, events, sets) top to bottom, a choice with one arrow
//   per option, an `<<if>>` with true / false, a random pick with one arrow per variant.
// Every edge and box comes from the dumps; nothing here parses dialogue text.
import { GraphDump } from './cli';
import { GraphEdge, GraphModel, GraphNode, NodeLangDump, SidePanel, SidePanelSection } from './nodelangApi';

const maxText = 46;

function clip(text: string): string {
	const flat = text.replace(/\s+/g, ' ').trim();
	return flat.length > maxText ? flat.slice(0, maxText - 1) + '…' : flat;
}

/** The scalar header args of each `title = node(...)` statement, by title. */
function headers(dump: NodeLangDump | undefined): Map<string, { key: string; text: string }[]> {
	const result = new Map<string, { key: string; text: string }[]>();
	for (const statement of dump?.statements ?? []) {
		if (statement.kind === 'node' && statement.type === 'node') {
			result.set(statement.name, statement.args.map((arg) => ({ key: arg.key, text: arg.value.text })));
		}
	}
	return result;
}

const shownHeaders = ['category', 'channel', 'select', 'once', 'priority', 'chance', 'cooldown'];

export interface DialogueGraph {
	model: GraphModel;
	/** Every dialogue node starts folded: the map first, the flow on demand. */
	folded: string[];
}

/** `name: ` — nothing for an option or an unnamed line (dumps before DirectorLab 0.4 wrote FName None as 'None'). */
function speaker(name: string): string {
	return name && name !== 'None' ? `${name}: ` : '';
}

export function buildDialogueGraph(dirlab: GraphDump, nodelang: NodeLangDump | undefined, title: string): DialogueGraph {
	const nodes: GraphNode[] = [];
	const edges: GraphEdge[] = [];
	const addEdge = (source: string, target: string, kind: GraphEdge['kind'], label: string, line: number, detail = ''): void => {
		if (source === target) return;
		if (edges.some((edge) => edge.source === source && edge.target === target && edge.label === label)) return;
		edges.push({ id: `e${edges.length}`, source, target, kind, label, detail, line });
	};
	const args = headers(nodelang);
	const steps = dirlab.steps;
	const lines = dirlab.lines;
	const variants = dirlab.variants ?? [];

	// Which dialogue node owns each step: nodes are contiguous step ranges in file order.
	const ordered = [...dirlab.nodes].sort((a, b) => a.firstStep - b.firstStep);
	const ownerOf = new Map<number, string>();
	ordered.forEach((node, i) => {
		const end = i + 1 < ordered.length ? ordered[i + 1].firstStep : steps.length;
		for (let step = node.firstStep; step < end; ++step) ownerOf.set(step, node.title);
	});
	const sourceLines = [...dirlab.nodes].map((node) => node.line).sort((a, b) => a - b);
	const lastLine = Math.max(0, ...steps.map((step) => step.line), ...lines.map((line) => line.line)) + 1;
	const nodeEnd = (line: number) => (sourceLines.find((other) => other > line) ?? lastLine + 1) - 1;

	// Beats start at a node's first step, at every step something jumps or branches to, and after every branch.
	const starts = new Set<number>(ordered.map((node) => node.firstStep));
	steps.forEach((step, i) => {
		if (step.type === 'Jump' || step.type === 'JumpIfFalse') starts.add(step.target);
		if (step.type === 'JumpIfFalse') starts.add(i + 1);
		if (step.type === 'Choice') for (let o = 0; o < step.count; ++o) starts.add(dirlab.options[step.target + o].target);
		if (step.type === 'VariantSelect') for (let v = 0; v < step.count; ++v) starts.add(variants[step.target + v].target);
	});
	const isBranch = (type: string) => type === 'Choice' || type === 'JumpIfFalse' || type === 'VariantSelect';
	// The box a step belongs to: branch steps are their own box, other steps join the beat that starts at or before them.
	const boxOf = new Map<number, string>();
	const flows = new Map<string, GraphNode>();
	const id = (owner: string, step: number) => `${owner}/s${step}`;

	for (const node of dirlab.nodes) {
		const header = args.get(node.title) ?? [];
		const trigger = header.find((arg) => arg.key === 'trigger')?.text;
		const rows = header.filter((arg) => shownHeaders.includes(arg.key)).map((arg) => `${arg.key}: ${arg.text}`);
		const report = dirlab.paths.find((path) => path.node === node.title);
		if (report) rows.push(`${report.paths.length}${report.hitLimit ? '+' : ''} path${report.paths.length === 1 ? '' : 's'}`);
		const box: GraphNode = { id: node.title, label: node.title, type: '', kind: 'block', line: node.line, endLine: nodeEnd(node.line), rows, children: [], style: { color: trigger ? 'blue' : undefined, layout: 'machine' } }; // an unfolded node reads top to bottom
		nodes.push(box);
		flows.set(node.title, box);
		if (trigger) {
			const triggerId = `trigger:${trigger}`;
			if (!nodes.some((n) => n.id === triggerId)) {
				nodes.push({ id: triggerId, label: trigger, type: 'trigger', kind: 'input', line: node.line, endLine: 0, rows: [], children: [], style: { color: 'blue' } });
			}
			addEdge(triggerId, node.title, 'wire', '', node.line);
		}
	}

	let current: GraphNode | undefined;
	steps.forEach((step, i) => {
		const owner = ownerOf.get(i);
		if (!owner) return;
		const container = flows.get(owner)!;
		if (isBranch(step.type)) {
			const label = step.type === 'Choice' ? 'choice' : step.type === 'JumpIfFalse' ? `if ${clip(step.expr)}` : 'random';
			const box: GraphNode = { id: id(owner, i), label, type: '', kind: 'node', line: step.line, endLine: step.line, rows: [], children: [], style: { color: step.type === 'Choice' ? 'orange' : step.type === 'JumpIfFalse' ? 'yellow' : 'purple' } };
			container.children.push(box);
			boxOf.set(i, box.id);
			current = undefined;
			return;
		}
		if (starts.has(i) || !current || ownerOf.get(i - 1) !== owner || isBranch(steps[i - 1].type)) {
			current = { id: id(owner, i), label: '', type: '', kind: 'node', line: step.line, endLine: step.line, rows: [], children: [] };
			container.children.push(current);
		}
		boxOf.set(i, current.id);
		// An End step carries the node's own line; it says nothing about where the beat is.
		if (step.type !== 'End') {
			current.endLine = Math.max(current.endLine, step.line);
			current.line = current.rows.length === 0 && !current.label ? step.line : Math.min(current.line, step.line);
		}
		const line = step.type === 'Line' ? lines[step.target] : undefined;
		const row = line ? `${speaker(line.speaker)}${line.text}` : step.type === 'Event' ? `<<event ${step.name}>>` : step.type === 'Set' ? `<<set ${step.name} = ${step.expr}>>` : step.type === 'Command' ? `<<${step.name}>>` : '';
		if (row) {
			if (!current.label) current.label = clip(row);
			else current.rows.push(clip(row));
		}
		if (step.type === 'Jump' || step.type === 'End') current = undefined;
	});
	for (const container of flows.values()) {
		for (const child of container.children) if (!child.label) child.label = '(no lines)';
	}

	// Edges between boxes. A target in another node lands on that node (its box when folded, its first beat open).
	const box = (step: number) => boxOf.get(step) ?? '';
	// A branch or option that only jumps lands where the jump goes (`-> Push. <<jump gate_push>>`).
	const follow = (to: number) => {
		for (let hops = 0; hops < 32 && steps[to]?.type === 'Jump'; ++hops) to = steps[to].target;
		return to;
	};
	const into = (from: number, to: number) => {
		to = follow(to);
		return ownerOf.get(to) === ownerOf.get(from) ? box(to) : (ownerOf.get(to) ?? '');
	};
	steps.forEach((step, i) => {
		const from = box(i);
		if (!from) return;
		const owner = ownerOf.get(i)!;
		const optionText = (lineIndex: number) => clip(lines[lineIndex]?.text ?? '');
		switch (step.type) {
			case 'Choice':
				for (let o = 0; o < step.count; ++o) {
					const option = dirlab.options[step.target + o];
					addEdge(from, into(i, option.target), 'edge', optionText(option.line), lines[option.line]?.line ?? step.line, option.if ? `if ${option.if}` : '');
				}
				break;
			case 'JumpIfFalse':
				addEdge(from, into(i, i + 1), 'edge', 'true', step.line);
				addEdge(from, into(i, step.target), 'edge', 'false', step.line);
				break;
			case 'VariantSelect':
				for (let v = 0; v < step.count; ++v) addEdge(from, into(i, variants[step.target + v].target), 'edge', `variant ${v + 1}`, step.line);
				break;
			case 'Jump': {
				const target = into(i, step.target);
				const name = steps[follow(step.target)] && ownerOf.get(follow(step.target)) !== owner ? ownerOf.get(follow(step.target)) : step.name;
				// A jump inside the node to its own end step is just "continue": the next beat, if any, already follows.
				if (target && target !== from) addEdge(from, target, ownerOf.get(follow(step.target)) === owner ? 'wire' : 'edge', name ? `jump ${name}` : '', step.line);
				break;
			}
			case 'End':
				break;
			default: {
				const next = i + 1;
				if (ownerOf.get(next) === owner && box(next) !== from) addEdge(from, box(next), 'wire', '', step.line);
			}
		}
	});
	// Drop edges into "(no lines)" end beats: they only mark where the node ends.
	const empty = new Set([...flows.values()].flatMap((c) => c.children.filter((child) => child.label === '(no lines)' && child.rows.length === 0).map((child) => child.id)));
	for (const container of flows.values()) container.children = container.children.filter((child) => !empty.has(child.id));
	const kept = edges.filter((edge) => !empty.has(edge.source) && !empty.has(edge.target));

	return {
		model: { title, dialect: 'directorlab', nodes, edges: kept, errors: [] },
		folded: dirlab.nodes.map((node) => node.title),
	};
}

/** The paths panel (owner Q-G6): every path dirlab walked through each node, its decisions as the headline and its
 *  lines underneath, each clickable; then the lines no node can reach. */
export function buildPathsPanel(dirlab: GraphDump): SidePanel {
	const byId = new Map(dirlab.lines.map((line) => [line.id, line]));
	const say = (id: string) => {
		const line = byId.get(id);
		return line ? { text: line.option ? `→ ${line.text}` : `${speaker(line.speaker)}${line.text}`, line: line.line } : { text: `#line:${id}`, line: 0 };
	};
	const sections: SidePanelSection[] = dirlab.paths.map((report) => {
		const node = dirlab.nodes.find((n) => n.title === report.node);
		const items: SidePanelSection['items'] = [];
		report.paths.forEach((path, index) => {
			const flags = [path.looped ? 'loops' : '', path.truncated ? 'cut short' : ''].filter(Boolean).join(', ');
			const head = path.decisions.length > 0 ? path.decisions.join(' · ') : 'straight through';
			const first = path.lines.length > 0 ? say(path.lines[0]).line : node?.line ?? 0;
			items.push({ text: `${index + 1}. ${head}${flags ? `  (${flags})` : ''}`, line: first, kind: path.truncated ? 'warning' : 'item' });
			for (const id of path.lines) items.push({ ...say(id), kind: 'detail' });
		});
		const count = `${report.paths.length} path${report.paths.length === 1 ? '' : 's'}`;
		return { title: report.node, node: report.node, line: node?.line ?? 0, note: report.hitLimit ? `${count}, limit hit` : count, items };
	});
	// A line no node reaches is never said: dirlab lists, per node, the lines that node cannot reach.
	const neverSaid: Set<string> = dirlab.paths.length === 0 ? new Set() : dirlab.paths.map((p) => new Set(p.unreached)).reduce((a, b) => new Set([...a].filter((id) => b.has(id))));
	if (neverSaid.size > 0) {
		sections.push({ title: 'Never reached', line: 0, note: `${neverSaid.size} line${neverSaid.size === 1 ? '' : 's'}`, items: [...neverSaid].map((id) => ({ ...say(id), kind: 'warning' as const })) });
	}
	return { title: 'Paths', sections };
}
