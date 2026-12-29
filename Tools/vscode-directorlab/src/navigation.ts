// DirectorLab navigation the generic NodeLang analysis cannot do: a node body is opaque text to NodeLang, so
// `<<jump name>>` inside it is found here. Completion of facts, enums and functions reads the committed environment dump
// (<project>/Director/dirlab_env.json, written by `dirlab.sh env-dump`). Pure functions, tested without VS Code.

export interface JumpRef {
	/** 0-based line and UTF-16 columns of the target name. */
	line: number;
	start: number;
	end: number;
	target: string;
}

const jumpPattern = /<<\s*jump\s+([A-Za-z_][A-Za-z0-9_]*)\s*>>/g;

export function findJumps(lines: readonly string[]): JumpRef[] {
	const out: JumpRef[] = [];
	lines.forEach((text, line) => {
		for (const match of text.matchAll(jumpPattern)) {
			const start = match.index! + match[0].lastIndexOf(match[1]);
			out.push({ line, start, end: start + match[1].length, target: match[1] });
		}
	});
	return out;
}

export function jumpAt(lines: readonly string[], line: number, character: number): JumpRef | undefined {
	return findJumps([lines[line] ?? ''])
		.map((jump) => ({ ...jump, line }))
		.find((jump) => character >= jump.start && character <= jump.end);
}

export interface DirlabEnvironment {
	hash: string;
	facts: { name: string; type: string }[];
	enums: { name: string; values: string[] }[];
	functions: { name: string; params: string[]; result: string }[];
}

export function readEnvironment(json: string): DirlabEnvironment {
	const value = JSON.parse(json) as Partial<DirlabEnvironment>;
	if (!Array.isArray(value.facts) || !Array.isArray(value.enums) || !Array.isArray(value.functions)) {
		throw new Error('dirlab_env.json: no facts / enums / functions');
	}
	return value as DirlabEnvironment;
}

export interface CompletionEntry {
	label: string;
	detail: string;
	kind: 'fact' | 'enum' | 'function';
}

/** `$fact` names, `Enum.Value`, functions with their signature. A possibly stale dump says so on every item. */
export function completions(env: DirlabEnvironment, stale: boolean): CompletionEntry[] {
	const note = stale ? '  (environment may be stale: run dirlab.sh env-dump)' : '';
	return [
		...env.facts.map((fact) => ({ label: `$${fact.name}`, detail: `fact: ${fact.type}${note}`, kind: 'fact' as const })),
		...env.enums.flatMap((e) => e.values.map((v) => ({ label: `${e.name}.${v}`, detail: `enum ${e.name}${note}`, kind: 'enum' as const }))),
		...env.functions.map((fn) => ({ label: fn.name, detail: `(${fn.params.join(', ')}) -> ${fn.result}${note}`, kind: 'function' as const })),
	];
}

/** Freshness cannot be proven without the editor: the dump is suspect when a config it is made from is newer. */
export function environmentMaybeStale(envMtimeMs: number, configMtimesMs: readonly number[]): boolean {
	return configMtimesMs.some((mtime) => mtime > envMtimeMs);
}
