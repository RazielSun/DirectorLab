import { existsSync, readFileSync, realpathSync, statSync } from 'node:fs';
import * as path from 'node:path';
import * as vscode from 'vscode';
import { SharedAnalyze } from './analyze';
import { defaultDirlabPath, dirlabCheck, isDirectorLabFile } from './cli';
import { buildDialogueGraph, buildPathsPanel } from './dialogueGraph';
import { completions, environmentMaybeStale, findJumps, jumpAt, readEnvironment } from './navigation';
import { NodeLangApi, nodeLangExtensionId } from './nodelangApi';

/** The extension's own folder, links resolved: this file is out/src/extension.js in it. */
const extensionDir = realpathSync(path.join(__dirname, '..', '..'));

function dirlabPath(folder: string): string {
	const configured = vscode.workspace.getConfiguration('directorlab').get<string>('dirlabPath', '');
	return configured ? configured.replace(/\$\{workspaceFolder\}/g, folder) : defaultDirlabPath(folder, extensionDir, existsSync);
}

function folderOf(document: vscode.TextDocument): string {
	return vscode.workspace.getWorkspaceFolder(document.uri)?.uri.fsPath ?? path.dirname(document.fileName);
}

/** `<<jump name>>` navigation (the body is opaque to NodeLang) and completion of facts, enums and functions. Header
 *  references (node args, wires) come from the NodeLang extension's own providers; VS Code merges both. */
function registerNavigation(api: NodeLangApi): vscode.Disposable[] {
	const selector: vscode.DocumentSelector = { language: 'directorlab', scheme: 'file' };
	const lines = (document: vscode.TextDocument) => document.getText().split(/\r?\n/);
	/** The top-level node a jump names, at its name, from NodeLang's analysis of the current text. */
	const nodeNamed = async (document: vscode.TextDocument, name: string): Promise<vscode.Range | undefined> => {
		const graph = api.analysis ? await api.analysis(document) : undefined;
		const node = graph?.nodes.find((n) => n.path.length === 1 && n.id === name);
		if (!node) return undefined;
		const line = node.name.line - 1;
		const start = Math.max(0, document.lineAt(line).text.indexOf(name));
		return new vscode.Range(line, start, line, start + name.length);
	};
	const environment = (document: vscode.TextDocument) => {
		const envPath = path.join(folderOf(document), 'Director', 'dirlab_env.json');
		try {
			const env = readEnvironment(readFileSync(envPath, 'utf8'));
			const configs = vscode.workspace.textDocuments.filter((d) => d.fileName.endsWith('.director.ng')).map((d) => statSync(d.fileName).mtimeMs);
			return { env, stale: environmentMaybeStale(statSync(envPath).mtimeMs, configs) };
		} catch {
			return undefined; // no dump: no completion rather than a guessed list
		}
	};
	const kinds = { fact: vscode.CompletionItemKind.Variable, enum: vscode.CompletionItemKind.EnumMember, function: vscode.CompletionItemKind.Function };
	return [
		vscode.languages.registerDefinitionProvider(selector, {
			async provideDefinition(document, position) {
				const jump = jumpAt(lines(document), position.line, position.character);
				const range = jump && (await nodeNamed(document, jump.target));
				return range ? new vscode.Location(document.uri, range) : undefined;
			},
		}),
		vscode.languages.registerReferenceProvider(selector, {
			provideReferences(document, position) {
				const all = lines(document);
				const jump = jumpAt(all, position.line, position.character);
				const word = document.getWordRangeAtPosition(position, /[A-Za-z_][A-Za-z0-9_]*/);
				const name = jump?.target ?? (word ? document.getText(word) : '');
				return findJumps(all)
					.filter((j) => j.target === name)
					.map((j) => new vscode.Location(document.uri, new vscode.Range(j.line, j.start, j.line, j.end)));
			},
		}),
		vscode.languages.registerCompletionItemProvider(selector, {
			provideCompletionItems(document) {
				const found = environment(document);
				if (!found) return [];
				return completions(found.env, found.stale).map((entry) => {
					const item = new vscode.CompletionItem(entry.label, kinds[entry.kind]);
					item.detail = entry.detail;
					return item;
				});
			},
		}, '$'),
	];
}

export async function activate(context: vscode.ExtensionContext): Promise<void> {
	const nodeLang = vscode.extensions.getExtension<NodeLangApi>(nodeLangExtensionId);
	const api = nodeLang ? await nodeLang.activate() : undefined;
	if (!api || api.apiVersion !== 1) {
		void vscode.window.showErrorMessage('DirectorLab: the NodeLang extension (razielsun.nodelang-vscode, API 1) is required. Run install.sh / install.ps1.');
		return;
	}
	// One `dirlab analyze` per save of a screenplay, shared by the check and the graph (NodeLang 0.6+ `run`); the config
	// file and older NodeLang extensions keep the plain check.
	const shared = new SharedAnalyze(api.runTool);
	const mtime = (fileName: string) => {
		try {
			return statSync(fileName).mtimeMs;
		} catch {
			return 0;
		}
	};
	const analyze = (fileName: string, folder: string) => shared.get(fileName, mtime(fileName), dirlabPath(folder), folder);
	context.subscriptions.push(
		new vscode.Disposable(
			api.registerChecker({
				source: 'dirlab',
				heavy: true, // every dirlab call starts a whole UnrealEditor-Cmd
				matches: isDirectorLabFile,
				command: (fileName, folder) => dirlabCheck(fileName, dirlabPath(folder)),
			}),
		),
		new vscode.Disposable(
			api.registerChecker({
				source: 'dirlab',
				heavy: true,
				matches: (fileName) => fileName.endsWith('.dlg.ng'),
				command: (fileName, folder) => dirlabCheck(fileName, dirlabPath(folder)),
				run: async (fileName, folder) => (await analyze(fileName, folder)).check,
			}),
		),
		...registerNavigation(api),
	);
	if (!api.registerGraphProvider) {
		void vscode.window.showWarningMessage('DirectorLab: the graph needs NodeLang extension 0.4 or later.');
		return;
	}
	// The dialogue graph: the file map, each node's flow on unfold (owner Q-G6). Built from `dirlab dump --json`, which
	// starts an editor (~10 s), so it follows saves, not keystrokes.
	context.subscriptions.push(
		new vscode.Disposable(
			api.registerGraphProvider({
				id: 'directorlab',
				matches: isDirectorLabFile,
				refresh: 'save',
				async build({ fileName, folder, dump }) {
					const result = await analyze(fileName, folder);
					if (!result.graph) {
						const errors = result.check.diagnostics.filter((d) => d.severity === 'error').map((d) => ({ line: d.line, message: d.message }));
						return { status: 'failed', message: result.check.message || 'The file does not compile; fix the problems first.', errors };
					}
					const graph = buildDialogueGraph(result.graph, dump, path.basename(fileName));
					return { status: 'ok', model: graph.model, folded: graph.folded, panel: buildPathsPanel(result.graph) };
				},
			}),
		),
		// Kept for muscle memory and keybindings: the preview is the NodeLang graph now.
		vscode.commands.registerCommand('directorlab.preview', () => vscode.commands.executeCommand('nodelang.showGraph')),
	);
}

export function deactivate(): void {}
