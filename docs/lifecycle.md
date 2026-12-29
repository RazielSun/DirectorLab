# DirectorLab lifecycle

Every terminal path calls `UDirLabConversation::Finish` once. It clears its line view, stops Sequencer, releases its staging handle, detaches callbacks, and broadcasts `OnEnded`.

Every started line emits exactly one subsystem line-end notification. Natural line completion maps to `Completed`; skip maps to `Skipped`; cancellation, drop, stale expiry and speaker loss map to `Interrupted`; errors and world teardown map to `Terminated`. Finish order is line-end, voice cancellation/stop, staging release, subsystem conversation-end, then the conversation's own `OnEnded`.

- A live victim of an explicit `interrupt: drop` ends with `Dropped` and broadcasts `OnEnded`, only once the interrupter
  has started: the victim is suspended first, and resumes in place when the interrupter fails to start.
- A `follow_up` runs after `Completed` and after `Skipped` (a skip is a fast-forward).
- Chain members (`chain`) are queued only when the winner started or waits in its channel's queue, never after a rejected
  winner.
- A queued arbitration request whose expiry passes never has a conversation. It only records `Expire(reason=Dropped)`.
- `Stale` is only for an already-created delayed conversation whose rule expiry passes before its first line.
- A delayed conversation without `expire` whose speaker is unavailable when the delay ends waits
  `DirLabSettings::SpeakerWaitSeconds` more (30 s; 0 = no limit), then ends with `SpeakerLost`.

World teardown and host unregistration end live conversations with `WorldEnd`; `dirlab.stop` ends them with `Cancelled`.

## Robustness

- **Start.** `Start` checks the profile and the host, then loads the node's own `<<sequence>>` assets: the conversation
  stays in `Loading` until they are resident, then waits its `delay` (`Delayed`), stages and runs. The scene holds
  its sequences and pins the current culture's voice of its lines until it ends; nothing is preloaded for the whole
  world unless `DirLabSettings::bPreloadAllSequences`.
- **Commit.** Once, plays, rule/speaker/topic cooldowns and pool cursors count a scene when it first
  presents something: its first line (also one passed over by a skip), its first choice, or a `Completed` / `Skipped`
  end. A scene that ends before that (`Stale` while delayed, `Dropped`, a failed start) is not a play and leaves no
  gap. While a limited rule (once, max_plays, cooldown, topic cooldown) has such a not-yet-presented conversation, a new
  trigger of it is rejected with `pending` (a queued one waits).
- **Saves.** `CaptureSaveState` leaves out the play and the once flag of scenes still running (cooldowns
  stay), so a load replays them; a scene cut by `WorldEnd` is rolled back the same way. `IsSafeToSave` is false while
  a presented scene still has a `<<set>>`, `<<event>>` or a jump out of its node ahead. `ApplySaveState` before the
  assets are installed only checks the shape and keeps the state; `InstallAssets` applies it. At world end the state
  (persistent facts, counters, cooldowns) goes to `UDirLabPersistentState` (game instance) and the next world's install
  takes it (`bCarryStateAcrossLevels`). Blueprint: `Capture Save State` / `Apply Save State` on both subsystems,
  `Is Safe To Save`, `Begin/End Skip Hold`, `Cancel Blocking Conversations`.
- **Staging.** The staging handle is released on the host that issued it, even after another host registered.
  The default host stages only locally controlled players, every one of them (split-screen); AI hold, damage off and
  hide are standalone-only.
- **Skip hold.** Only a skippable blocking scene that is not suspended under an interruption is skipped; a hold
  whose scene gets suspended is dropped.
- **Role actors.** `OnEndPlay` (destroyed or streamed out) of a role actor ends the conversation with
  `SpeakerLost`; world teardown reasons (PIE end, quit, level transition) are left to `WorldEnd`. A role bound to an
  actor that is gone is an unavailable speaker, and a positional line without its actor gets no voice (never 2D).
- **Errors.** Every `Error` end logs a Warning `<rule> ended with Error at step <pc>: <cause>`; a failed `<<set>>`
  logs a Warning and the script goes on. A voice load slower than `VoiceLoadTimeout` (5 s) falls back to the subtitle
  timing (`VoiceFallback:load_timeout`); a sound whose end never arrives ends 2 s after its duration.
- **Network.** No `UDirLabSubsystem` and no `UDirLabUISubsystem` on a dedicated server (unless
  `bRunOnDedicatedServer`); every client and a listen server run their own story, which is not replicated.
- **Maps.** With `UDirLabSettings::Maps` set, a world loaded from any other map asset gets neither subsystem; empty
  runs on every map. Worlds that are not map assets on disk (transient, `/Temp`, automation) are never filtered.
- **Activation on request.** With `bActivateOnRequest` an allowed world stays dormant after BeginPlay (no
  install, triggers rejected `runtime_disabled`, no default host or presenters) until `UDirLabSubsystem::Activate`.
  The plain way is `UDirLabDirectorComponent` on the game mode: the modes that carry it run the director, the others
  do not. `Deactivate` ends live scenes with `WorldEnd` (not played) and keeps the narrative state for the next
  activation and the next level.

## Exact rules

- **Played = Completed or Skipped.** A scene is a play only when it ends `Completed` or
  `Skipped`. Every other end of a scene that already presented something (`Cancelled` - player death through
  `CancelBlockingConversations`, `StopAll`, `dirlab.stop` -, `SpeakerLost`, `Dropped`, `Error`, `Stale`, `WorldEnd`,
  `Reloaded`) rolls its commit back: the play and the once flag go, a sequential pool steps back to it. Its remaining
  `<<set>>`s never ran, so it plays again. Cooldowns, topics and gaps stay (they only space scenes out).
- **Loads.** An accepted `ApplySaveState` first ends every live conversation with `Reloaded` (listeners hear
  it, the commit is rolled back, nothing more of the scene runs), then replaces facts and counters.
- **Skip with refused staging** ends with `Error` (a failed start), never `Skipped`.
- **Tick order.** Each tick: pacing, then ends of the last tick are settled (expired queue entries, ended
  conversations leave their channel and start its gap, follow-ups are enqueued, interrupted scenes resume), then the
  trigger FIFO is drained, then holds, queues and the conversations advance. A trigger fired from `OnConversationEnded`
  sees the freed slot and the gap.
- **Interruptions.** `interrupt: restart` replays the node's lines and choices from its entry but never
  runs a `<<set>>` or `<<event>>` it already ran; a scene interrupted while `Loading` or `Delayed` simply continues
  (staging, `OnConversationStarted` and the async load happen once, when it starts). A line cut off by an interruption
  that replays it (`bRestartInterruptedLine`, or a restart) ends at once with `Interrupted` for presenters, performers
  and `GetLineViews` alike, and is presented again on resume. A plain `Pause` keeps the line (frozen) for all of them.
- **Re-entrancy.** While DirectorLab broadcasts an event (line, choice, conversation, staging, script event),
  `Stop`, `RequestSkip`, `SkipLine`, `Choose` / `ChooseById`, `StopAll` and `CancelBlockingConversations` called from a
  listener run right after the outermost broadcast, in call order: every listener hears an event before what follows
  it. `Choose` returns true when the option is valid and applies it then (only to the same choice).
- **Choice timeout.** `-> Text [default timeout=10]` marks the option chosen when the player does not choose
  within 10 s (`FDirLabChoiceView::DefaultOptionId` / `TimeoutSeconds`; the clock stops while the scene is paused,
  and while a presenter holds it with `HoldChoiceTimeout`: the default widget holds a choice it queues behind another
  and releases it with a full window when it shows it). A presenter registered late is shown the choices already open.
- **Saves.** Only plays of `once` / `max_plays` rules are saved; a capture never exceeds
  `FDirLabSaveState::MaxEntries` per array (the least important entries go, with a warning).
  `UDirLabPersistentState::ResetForNewGame` ("New Game") forgets the carried state and resets the live world.
- **Errors.** The first failure of each rule's expression logs a warning (status, byte offset, source in the
  editor); a function no provider evaluates logs an error once. `dirlab.trace [N]` prints the last N decisions.
- **Hearing.** A trigger without an origin (`Origin` zero, `TriggerWithRoles` with the identity transform) is
  heard from the actor of its first speaker; a speaker without an actor is never out of earshot.

- **Event order.** Every event has one dispatch path (`UDirLabSubsystem::Dispatch*`): the native delegate
  (`OnLineStarted`, ...; its listeners in reverse binding order), then the presenters (registration order) and the
  performers of the line's actors, then the Blueprint mirror (`OnLineStartedEvent`, ...), all inside one broadcast
  scope. `OnLineViewsChanged` is gone (it had no listener and fired every frame); poll `GetLineViews` or be a
  presenter.
- **Performance.** Fact slots for expressions are cached until a fact changes; a trigger looks only at the rules of
  its concept; a channel's `hold` is evaluated once per tick (a fact changed during a tick is seen by holds on the next);
  the decision trace is a ring, off in Shipping unless `dirlab.TraceEnabled 1`.

## Staging contract

What game code and bridge plugins (input blocking, camera adoption, animation adoption) build on. All of it is on `UDirLabSubsystem`, game thread only.

- `OnStagingBegan(const FDirLabStagingInfo&)` - a scene acquired its staging from the host: after its delay and load,
  right before `OnConversationStarted`. Never for a scene without a profile (or with the default profile).
- `OnStagingEnded(const FDirLabStagingInfo&)` - its staging was released: inside `Finish`, after the host's
  `ReleaseStaging` and before `OnConversationEnded`. Pairs with `OnStagingBegan` by `StagingId`, once per staging,
  for every end reason (also `WorldEnd`). A scene suspended under an interruption keeps its staging (no event).
- Blueprint mirrors `OnStagingBeganEvent` / `OnStagingEndedEvent`; `GetActiveStagings()` (live, oldest first);
  `IsActorStaged(Actor)` (a role actor of a live staging, or a staged local player's pawn or controller);
  `IsLocalPlayerStaged(PlayerController)`; `GetStagedActors(Info)` / `GetStagedLocalPlayers(Info)`.
- `FDirLabStagingInfo`: `StagingId` (unique per world), `Conversation` (weak), `Profile`, `Channel`, `Request` - the
  resolved `FDirLabStagingRequest`: `Input` (Full / Look / None), `Hud`, `Camera` (Keep / Sequence), `Ai`,
  `bDamageOff`, `bHideOthers`, `HideRoles`, `Participants` and `RoleActors` (the role actors), `LocalPlayers`,
  fades, `bSkippable`, `BlendOut`.
- `LocalPlayers` (split-screen): the locally controlled players whose pawn (or controller) is a role actor of
  the scene; when none is, the listener's player (the host's `GetListener`), which is also the player a `<<sequence>>`
  camera cut is shown to. Input, HUD and fades of the default host apply to exactly these players; other split-screen
  players keep playing. A request built by hand (empty `LocalPlayers`) is applied by the default host to every local
  player. A remote player's controller is never in it.
- Bridge rules of thumb: block input for `Request.Input != Full` on `LocalPlayers`; leave the camera alone for
  `Camera == Sequence`; treat `Participants` as cast (no autonomous behaviour switch while staged). Undo on the
  `OnStagingEnded` with the same `StagingId` (it always comes); nested stagings of one actor end in any order, so count
  them per actor.
