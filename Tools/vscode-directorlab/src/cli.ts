// DirectorLab's native tool. Checks run through the NodeLang extension (registerChecker); the preview runs
// `dirlab dump --json` through its runTool, so .ps1 / .cmd handling and the missing-tool state live in one place.
import * as path from 'node:path';
import { ExecResult, ToolRun } from './nodelangApi';

export type RunTool = (run: ToolRun, cwd: string) => Promise<ExecResult>;

export function isDirectorLabFile(fileName: string): boolean {
	return fileName.endsWith('.dlg.ng') || fileName.endsWith('.director.ng');
}

/** The default entry point: dirlab.ps1 on Windows, dirlab.sh elsewhere, from the plugin in the workspace; else from the
 *  plugin this extension is linked from (`extensionDir` with links resolved), wherever that plugin lives. */
export function defaultDirlabPath(folder: string, extensionDir: string, exists: (file: string) => boolean, platform: NodeJS.Platform = process.platform): string {
	const script = platform === 'win32' ? 'dirlab.ps1' : 'dirlab.sh';
	const inWorkspace = path.join(folder, 'Plugins', 'DirectorLab', 'Tools', script);
	const besideExtension = path.join(path.dirname(extensionDir), script);
	return !exists(inWorkspace) && exists(besideExtension) ? besideExtension : inWorkspace;
}

export function dirlabCheck(fileName: string, dirlab: string): ToolRun {
	return { command: dirlab, args: ['check', '--json', fileName] };
}

export function dirlabDump(fileName: string, dirlab: string): ToolRun {
	return { command: dirlab, args: ['dump', '--json', fileName] };
}

export interface GraphDump {
	schema: 'dirlab.dump/1';
	file: string;
	name: string;
	nodes: { title: string; line: number; firstStep: number }[];
	steps: { index: number; type: string; line: number; target: number; count: number; exit: number; name: string; expr: string }[];
	lines: { id: string; speaker: string; text: string; option: boolean; line: number }[];
	options: { line: number; if: string; target: number }[];
	/** Added with the graph view (DirectorLab 0.3): a VariantSelect step's Index/Count address this table. */
	variants?: { line: number; target: number; weight: number }[];
	variables: string[];
	facts: { name: string; type: string }[];
	paths: { node: string; hitLimit: boolean; unreached: string[]; paths: { lines: string[]; decisions: string[]; truncated: boolean; looped: boolean }[] }[];
}

export const dirlabDumpSchema = 'dirlab.dump/1';

/** Checks the shape before the graph trusts it; a dirlab of another version fails here with a message. */
export function readDirlabDump(json: string): GraphDump {
	const value = JSON.parse(json) as Partial<GraphDump> | null;
	const fail = (what: string): never => {
		throw new Error(`dirlab dump: ${what} (expected schema ${dirlabDumpSchema}; rebuild the editor so dirlab matches this extension)`);
	};
	if (!value || typeof value !== 'object') fail('not an object');
	if (value!.schema !== dirlabDumpSchema) fail(`schema is ${JSON.stringify(value!.schema)}`);
	for (const key of ['nodes', 'steps', 'lines', 'options', 'variants', 'paths'] as const) if (!Array.isArray(value![key])) fail(`no ${key}`);
	for (const step of value!.steps!) if (typeof step.index !== 'number' || typeof step.type !== 'string' || typeof step.line !== 'number') fail('a step without index, type or line');
	return value as GraphDump;
}

export type DumpResult = { status: 'ok'; dump: GraphDump } | { status: 'missing' | 'failed'; message: string; errors?: { line: number; message: string }[] };

/** dirlab's diagnostics: one JSON object per line (`{line, message, severity}`); other lines are skipped. */
export function diagnosticLines(stdout: string): { line: number; message: string }[] {
	const result: { line: number; message: string }[] = [];
	for (const text of stdout.split(/\r?\n/)) {
		try {
			const item = JSON.parse(text) as { line?: number; message?: string; severity?: string };
			if (typeof item.message === 'string' && item.severity !== 'warning') result.push({ line: item.line ?? 0, message: item.message });
		} catch {
			/* not a diagnostic line */
		}
	}
	return result;
}

export async function runDump(fileName: string, dirlab: string, cwd: string, runTool: RunTool): Promise<DumpResult> {
	const run = dirlabDump(fileName, dirlab);
	const result = await runTool(run, cwd);
	if (result.code === 'missing') return { status: 'missing', message: `Tool not found: ${run.command}.` };
	// A failed compile prints diagnostics lines instead of a graph; Problems already shows them from the check.
	if (result.code === 1) return { status: 'failed', message: 'The file does not compile; fix the problems first.', errors: diagnosticLines(result.stdout) };
	if (result.code !== 0) return { status: 'failed', message: `${run.command} failed (exit ${result.code}): ${result.stderr.trim()}` };
	try {
		return { status: 'ok', dump: readDirlabDump(result.stdout) };
	} catch (error) {
		return { status: 'failed', message: error instanceof Error ? error.message : String(error) };
	}
}
