# DirectorLab formats

## Screenplay (`.dlg.ng`)

Files begin with `#! nodelang 0.5 directorlab`. Each declaration is an identified `node(...)` with a triple-quoted screenplay body. The body supports speaker and narration lines, `->` choices, `<<if>>`, `<<set>>`, `<<jump>>`, `<<event>>`, `<<wait>>`, and typed `<<sequence <soft-path> marker=<label> to=<label> wait=true>>` commands.

Options take tags like lines do: a trailing ` [key=value ...]` after the option text (before or after `<<if>>`), for
example `-> Calm down. [tone=calm slot=up] #line:c1`. The tags reach `FDirLabLineView::Tags` of the option views;
brackets inside the text, or glued to its last word, stay text. An option's stable id is its `#line:` id
(`UDirLabConversation::ChooseById`).

Sequences: every `<<sequence path marker=A to=B>>` plays one segment and stops on marker `B`. Consecutive segments of
the same asset share one player and sequence actor (a segment that starts on the previous `to` continues without a
jump); another asset replaces the player and keeps the saved gameplay camera. A paused or interrupted conversation
holds its shot; only reaching `to` (or the end of the sequence) ends a segment.

Skipping: `RequestSkip` (profile `skippable: true`) fast-forwards the scene: lines are passed over, waits end, shots are
not played but their end is put on screen, `<<set>>` and `<<event>>` still run, and the fast-forward stops at a choice
(the player decides). A delayed or paused scene is fast-forwarded too; a suspended one stays paused at the choice.
`SkipLine` ends the line on screen only; in a scene with a profile it obeys `skippable`.

Tag vocabulary: `meta(name: emotion, values: "calm, nervous")` in the `.director.ng` declares a tag key (and, with
`values`, its allowed values). Once any `meta` is declared, every line and option tag must use a declared key
(`weight`, `to`, `short` are built in) and an allowed value; without any `meta`, tags are free. `[to=Role]` names the
line's listener (`FDirLabLineView::Listener` / `ListenerActor`); without it the listener is the previous other speaker,
else the host's listener. `[short="..."]` on an option is its paraphrase (`FDirLabOptionView::ShortText`). `[default timeout=10]` on an option makes it the choice's default, chosen when the player has not chosen within `timeout` seconds (`FDirLabChoiceView::DefaultOptionId`, `TimeoutSeconds`; without `timeout` it is only marked).

Profiles also take `blend_out: <seconds>`: the camera blend back to gameplay when the scene's sequence ends (default
`DirLabSettings::CameraReturnBlend`). `TriggerWithRoles` passes the scene origin as a transform; sequences play
relative to its location and rotation.

Choices: `OnChoiceStarted` (with the visible options) pairs with `OnChoiceEnded(Chosen | Interrupted | Finished)`; a
choice interrupted by a pause is announced again on resume. Console: `dirlab.choose <index | option id>`.

Rule arguments, all optional and named:

| Argument | Value | Meaning |
|---|---|---|
| `trigger` | name | the concept that asks for this scene |
| `when` | expression | must be true to start |
| `criteria` | list of expressions | how specific the scene is; more true ones win |
| `priority` | integer, 0 | the highest priority wins first |
| `weight` | number > 0, 1 | share in a random pick |
| `chance` | 0..1, 1 | probability of starting when chosen |
| `once` | `true` / `false` | plays one time |
| `max_plays` | integer ≥ 1 | plays at most this often |
| `cooldown` | seconds, or a list of them | the rule's pause after a start |
| `cooldown_reset` | seconds, 0 | silence after which a cooldown list begins again |
| `speaker_cooldown` | seconds | pause for the speaker |
| `topic`, `topic_cooldown` | name, seconds | pause for every rule with the topic |
| `channel`, `pool`, `profile` | names | declared in the `.director.ng` |
| `category` | `story` / `squad` / `combat` / `ambient` | takes the defaults the `.director.ng` gives it |
| `roles` | list of names | the roles the trigger must fill |
| `hear` | cm, 0 = the channel's `hear` | how far from the listener the scene may start |
| `delay` | seconds | wait before the first line |
| `expire` | seconds, 0 | how long a queued or waiting scene stays valid |
| `speaker_lost` | `continue` / `end` | what happens when the speaker is lost |
| `interrupt` | `resume` / `restart` / `drop` | what happens to this scene when another interrupts it |
| `follow_up` | name | the concept triggered when the scene completes |
| `select`, `repeat_after` | `random` / `sequential`, integer | line variants, see below |

Rule arguments are typed NodeLang values. `roles` is one comma-separated string, for example `roles: "Speaker, Downed"` (spaces are trimmed and each item is validated); or a list, `roles: [Speaker, Downed]`. Stable `#line:<id>` suffixes are generated transactionally by the importer and are String Table keys.

Variants (DL1): a node with `select: random|sequential` (and optional `repeat_after: N`, the number of recent random picks not to repeat) and two or more top-level speaker lines compiles to one rule with one variant-selection step. Each trigger plays exactly one line, so counters, cooldowns and traces stay rule-owned. Every variant keeps its `#line:` id and String Table key. `[weight=N]` (finite, > 0, default 1) is valid only on variant lines. Commands, choices and flow inside a variant block are an import error. Random picks use the director's random stream; a sequential cursor advances only when the chosen line actually starts.

Cooldown steps: `cooldown: [6, 12, 24]` gives each start in a row the next, usually longer, cooldown; the last step repeats. `cooldown_reset: S` begins the steps again after S seconds without a start (0, the default, means never). Make it longer than every step but the last: a start after a step as long as the reset begins the row again (the importer warns). Queued or rejected candidates do not advance the steps.

Topics: rules with the same `topic` share `topic_cooldown`: a start closes the topic for that long, for every rule and speaker.

Speakers: `speaker_lost: continue|end` says what a scene does when its speaker becomes unavailable. `continue` (default) still plays the line; `end` ends the scene with `SpeakerLost`. A delayed scene does not start without its speaker: it waits up to its `expire`, else up to `DirLabSettings::SpeakerWaitSeconds` after the delay (30 s; 0 means no limit).

Criteria: `criteria: "[a, b]"` is a list of bool expressions, each its own program; `[]` is valid and scores 0. A criterion that fails to evaluate counts as false. Among candidates of the highest priority, the one with the most true criteria wins before the pool, weight, anti-repeat and least-recently-played rules apply.

Rule defaults: `max_plays` is unlimited unless given (`once` is the one-shot switch); `expire` 0 means a queued request never expires; `hear` 0 means unlimited. Expressions also offer `fact("Key")`, `fact("Key", role)` and `has("Prefix")`; a role resolves to its stable speaker id, `$name` variables keep their prototype meaning.

## Director config (`.director.ng`)

Exactly one config per project, set in `UDirLabSettings::DirectorConfig`. It begins with `#! nodelang 0.5 directorlab.config` and holds at most one `director(...)`, anonymous `fact(...)` declarations, and named `channel`, `pool`, `profile` and `speaker` declarations. Names are unique across named kinds; an unknown argument is an error.

- `director(...)`: `global_gap`, `story_silence`, `seed` (integer, 0 means 0), `seconds_per_character`, `min_line_seconds`, `line_padding` (all >= 0), `max_deferred_triggers` (>= 1).
- `channel(...)`: `slots` >= 1, `per_speaker` in 1..slots (default `slots`), `gap` >= 0, `queue` bool, `hold` expression string, `hear` >= 0, `kind: spatial|radio`.
- `pool(...)`: `select: random|sequential|all`, `repeat_after` >= 0, `loop` bool.
- `profile(...)`: `input: full|look|none`, `hud: full|subtitles|none`, `camera: keep|sequence` (`focus` is an error), `ai: run|hold|freeze` (`freeze` warns and aliases `hold`), `damage: on|off`, `hide: others` or a role string, `fade_in`, `fade_out`, `skip_hold` >= 0, `skippable` bool.
- `speaker(...)`: `display` (becomes a String Table entry keyed by the speaker name in namespace `DirectorLab.<asset>.Speakers`), `color: "#RRGGBB"`, `radio` bool, and optional identifier `icon` for the subtitle model.
- `pacing(low:, high:, hold_down:, post:, rise_half_life:, fall_half_life:)`: at most one; `0 <= low < high <= 1`, times >= 0 (defaults 0.3, 0.7, 4, 6, 0.5, 3). Declaring it adds the built-in number fact `$intensity` in [0,1] (not persisted; declaring your own `intensity` is an error). The director smooths the host's target with `alpha = 1 - 2^(-dt/half_life)` (rise half-life when the target is above the current value, fall otherwise; 0 is instant) on its fixed-delta tick. Phases are `calm`, `tense`, `combat`, `post`: tense at `>= low`, combat at `>= high`, upward changes at once, downward changes after `hold_down` seconds, and leaving combat enters `post` for `post` seconds before normal evaluation (a renewed fight ends it early).
- `name = budget(category:, phase:, seconds:, window:)`: while the phase is active, rules of `category` may use at most `seconds` of airtime per rolling `window`. A line start reserves its expected duration, the end replaces it with the elapsed time, a cancel releases what was not spent. A candidate that would exceed the budget is rejected in arbitration (`budget`). Needs `pacing(...)`.
- `fact(name:, type:, persist:, ttl:, optional:)`: declares each `$name` and `fact('name', Role)` key. `type` is `bool`, `number`, `string` or `name`; `persist` defaults false; `ttl` is positive when present and cannot be combined with `persist`; `optional: true` permits `none`, otherwise missing values use their type zero.

DirectorLab builds its expression environment from the declarations and every registered `IDirLabFunctionProvider`, plus the built-in `DirectorLab.Core` provider, so a project without C++ imports and runs (facts and `has()` need no provider). A provider supplies world-free enum and function signatures during import, checks and runtime startup, and evaluates its own functions (`EvaluateFunction`; a function nobody evaluates logs an error once, its condition is false). A provider with a namespace (`GetNamespace() = "anim"`) exposes `anim.is_playing(Unit)`; plain names from two providers are an import error that names both. Providers are composed in provider-id order; with one contributing provider the environment hash and function ids are what they were before composition (content stays valid). Any provider change needs a reimport; the editor reimports stale `/Game/Director` content on startup (`bAutoReimportStaleContent`) and an unattended run logs which assets are stale and the command. `fact('Key', Role)` accepts only a declared literal key; `has('Prefix') -> bool` keeps its existing prefix meaning.

`category(name:, channel:, priority:, expire:, hear:, phases:)` (DL2; `phases` is a quoted list such as `"calm, tense"` and needs `pacing(...)`; a rule may start only in a listed phase) gives a fixed category header defaults. Resolution order is the node's own value, then the category default, then the channel or runtime default; the importer stores the resolved headers, so the runtime does no lookup. `channel` must name a declared channel.

Categories are the fixed set `story`, `squad`, `combat`, `ambient`. `sum(channel.slots)` must fit the subtitle row pool. A screenplay is checked against the config: unknown channel, category, pool, profile or non-role speaker fails with the screenplay's file and line, and a `camera: sequence` profile needs a `<<sequence>>` command in the rule body. The commandlet `check` validates the whole `Director/` folder together; an import without a configured config only warns that references are unchecked.

## Voice entries

When `UDirLabSettings::VoiceRoot` is non-empty, screenplay import queries the asset registry below `<root>/<culture>/<line-id>`. Matching `USoundWave` assets become sorted soft-reference entries on the imported script; missing lines are valid and use text timing. Runtime selects the current culture and never constructs an asset path. `None`, `OnTrigger` and `OnLoad` control when the subsystem cache requests those authored references.

## Selection and arbitration notes

- Filters run in a fixed order: once/max_plays; rule, speaker and topic cooldowns (`cooldown`, `speaker_cooldown`, `topic_cooldown`); global gap and story silence; phase (`phase`); required roles; speaker available; hearing; `when`; criteria (scored, never a rejection); chance. Each rejection is one trace entry with its reason. `story_silence` blocks a `story` rule for `story_silence` seconds after any `story` conversation ended; `global_gap` blocks every rule for `global_gap` seconds after any conversation ended.
- A queued request is rechecked through the `when` step when its channel can take it. Time-based blockers (cooldowns, global gap, story silence) make it wait; any other failure drops it with a `Reject` trace. Chance is never rerolled. A fresh `story` request held back only by global gap or story silence, on a channel with `queue: true`, is queued (with its `expire`) instead of rejected, once the presence filters pass and chance is rolled; a rule that can play now still wins the decision. On a channel without `queue` it is rejected as before.
- Pool cursor, history, counters and cooldowns change only when a conversation presents its first line or choice (or completes); a scene that goes stale while delayed or fails to start changes none of them. A limited rule (once, max_plays, cooldown, topic cooldown) with a started but not yet presented conversation rejects a new trigger with `pending`, a waiting reason for a queued request.
- An expression that is written but cannot run (never compiled, unknown bytecode) is an error, never "true"; expressions are checked against the environment the installed config and the registered provider build now, so a provider change after install makes old programs fail with `BadProgram` (logged once) instead of calling other functions.
- `<<sequence path ...>>` resolves through the script asset's sequence table by the path text as written (the importer stores the soft reference, which renames and the cook keep pointing at the asset), then by the path itself with a warning.
- `FDirLabSaveState` (version 3) is applied atomically or not at all; before the assets are installed it is kept and applied by the install. A capture taken during a scene saves that scene as not played. It also carries the story-silence remainder and the random stream's current seed, the cooldown steps, budget entries (duration plus remaining window time) and DL1 variant cursors and histories. Applying a version 1 save keeps every v1 field and starts the v2 state empty; a version 2 save also keeps its budgets and variants; capture always writes version 3. An unknown rule, group or budget, a non-finite or negative value or an array over its bound rejects the whole apply. A live budget reservation is saved conservatively as used expected duration; applying restores no reservation handle.
- Trace entries for Start and Reject get ` score=N/M` (true criteria of authored criteria) only in a decision where at least one candidate authored criteria; otherwise the trace text is unchanged.
