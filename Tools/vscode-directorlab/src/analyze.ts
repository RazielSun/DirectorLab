// One dirlab run per save of a screenplay. `dirlab analyze --json` starts one editor and
// returns both the check's diagnostics and the graph dump; the checker and the graph provider each ask for the same
// saved file and share the run instead of starting the editor twice (~10 s each).
import { GraphDump, readDirlabDump, RunTool } from './cli';
import { CheckResult, ToolRun } from './nodelangApi';

export const analyzeSchema = 'dirlab.analyze/1';

export interface AnalyzeResult {
	check: CheckResult;
	/** The graph when the file compiled; otherwise undefined (the diagnostics say why). */
	graph?: GraphDump;
}

export function dirlabAnalyze(fileName: string, dirlab: string): ToolRun {
	return { command: dirlab, args: ['analyze', '--json', fileName] };
}

/** Reads `dirlab analyze --json` output; a missing tool, a crash or another schema is a failed check, never a pass. */
export function readAnalyze(stdout: string, stderr: string, code: number | 'missing', command: string): AnalyzeResult {
	const failed = (message: string): AnalyzeResult => ({ check: { status: 'failed', diagnostics: [], message } });
	if (code === 'missing') return { check: { status: 'missing', diagnostics: [], message: `Tool not found: ${command}. Build the editor, then run "NodeLang: Re-run Checks".` } };
	if (code !== 0 && code !== 1) return failed(`${command} failed (exit ${code}): ${stderr.trim()}`);
	let value: { schema?: unknown; diagnostics?: unknown; graph?: unknown };
	try {
		value = JSON.parse(stdout);
	} catch (error) {
		return failed(`Unreadable dirlab output: ${String(error)}`);
	}
	if (value.schema !== analyzeSchema || !Array.isArray(value.diagnostics)) {
		return failed(`dirlab analyze: schema is ${JSON.stringify(value.schema)}, expected ${analyzeSchema} (rebuild the editor so dirlab matches this extension)`);
	}
	let graph: GraphDump | undefined;
	if (value.graph !== null && value.graph !== undefined) {
		try {
			graph = readDirlabDump(JSON.stringify(value.graph));
		} catch (error) {
			return failed(error instanceof Error ? error.message : String(error));
		}
	}
	const stale = /stale environment/i.test(stderr);
	return {
		check: { status: stale ? 'stale' : 'ok', diagnostics: value.diagnostics as CheckResult['diagnostics'], message: stale ? stderr.trim() : '' },
		graph,
	};
}

/** The run for a file's current save, shared by whoever asks first and second. Keyed by file and modification time. */
export class SharedAnalyze {
	private readonly runs = new Map<string, { mtime: number; result: Promise<AnalyzeResult> }>();

	constructor(private readonly runTool: RunTool) {}

	get(fileName: string, mtime: number, dirlab: string, cwd: string): Promise<AnalyzeResult> {
		const cached = this.runs.get(fileName);
		if (cached && cached.mtime === mtime) return cached.result;
		const run = dirlabAnalyze(fileName, dirlab);
		const result = this.runTool(run, cwd).then((r) => readAnalyze(r.stdout, r.stderr, r.code, run.command));
		this.runs.set(fileName, { mtime, result });
		return result;
	}
}
