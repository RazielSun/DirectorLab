// The part of the NodeLang extension's exported API (Plugins/UnrealNodeLang/Source/ThirdParty/NodeLangLibrary/editors/vscode/src/api.ts) this
// extension uses. Structural copy: the two extensions build separately. Checked against apiVersion at activation.
export interface ToolRun {
	command: string;
	args: string[];
}

export type ExecResult = { stdout: string; stderr: string; code: number | 'missing' };

export interface Checker {
	source: string;
	matches(fileName: string): boolean;
	command(fileName: string, folder: string): ToolRun;
	heavy?: boolean;
	/** NodeLang extension 0.6+: the checker runs itself (used to share one dirlab run with the graph). */
	run?(fileName: string, folder: string): Promise<CheckResult>;
}

export interface CheckResult {
	status: 'ok' | 'stale' | 'missing' | 'failed';
	diagnostics: { code: string; severity: 'error' | 'warning'; file: string; line: number; col: number; length: number; message: string }[];
	message: string;
}

// The graph model the NodeLang view draws (vscode-nodelang src/graph/model.ts), structurally.
export interface GraphNode {
	id: string;
	label: string;
	type: string;
	kind: 'node' | 'block' | 'param' | 'input' | 'output' | 'any';
	line: number;
	endLine: number;
	rows: string[];
	children: GraphNode[];
	style?: { color?: string; shape?: 'state'; layout?: 'machine' };
}

export interface GraphEdge {
	id: string;
	source: string;
	target: string;
	kind: 'wire' | 'read' | 'edge';
	label: string;
	detail: string;
	line: number;
}

export interface GraphModel {
	title: string;
	dialect: string;
	nodes: GraphNode[];
	edges: GraphEdge[];
	errors: { line: number; message: string }[];
}

/** NodeLang's CLI dump (the part this extension reads: node headers). */
export interface NodeLangDump {
	statements: { kind: string; name: string; type: string; line: number; args: { key: string; value: { kind: string; text: string } }[] }[];
}

export interface SidePanelSection {
	title: string;
	line: number;
	node?: string;
	note?: string;
	items: { text: string; line: number; kind?: 'item' | 'warning' | 'detail' }[];
}

export interface SidePanel {
	title: string;
	sections: SidePanelSection[];
}

export type GraphBuild =
	| { status: 'ok'; model: GraphModel; folded?: string[]; panel?: SidePanel }
	| { status: 'failed'; message: string; errors?: { line: number; message: string }[] };

export interface GraphProvider {
	id: string;
	matches(fileName: string): boolean;
	refresh: 'edit' | 'save';
	build(input: { fileName: string; folder: string; dump: NodeLangDump }): Promise<GraphBuild>;
}

export interface NodeLangApi {
	apiVersion: 1;
	registerChecker(checker: Checker): () => void;
	runTool(run: ToolRun, cwd: string): Promise<ExecResult>;
	/** NodeLang extension 0.4+. */
	registerGraphProvider?(provider: GraphProvider): () => void;
	/** NodeLang extension 0.5+: the library's analysis (node ids, name spans) of the document's current text. */
	analysis?(document: import('vscode').TextDocument): Promise<AnalysisView | undefined>;
}

/** The part of `nodelang graph --json` this extension reads. */
export interface AnalysisView {
	nodes: { id: string; kind: string; path: number[]; name: { line: number; column: number; length: number } }[];
}

export const nodeLangExtensionId = 'razielsun.nodelang-vscode';
