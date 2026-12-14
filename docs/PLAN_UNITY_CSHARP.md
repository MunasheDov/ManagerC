# ManagerC — Unity & C# Visualization Roadmap (Planned)

Future milestones synthesized from Unity/C# developer workflows (Rider, NDepend, LogicTruss, ProjectSignal) to bridge the gap between static C# code topology and Unity's asset-driven runtime wiring.

## Milestone 1: Asset-to-Code Wiring Graph (`.unity` / `.prefab` / `UnityEvent`)
- **Goal:** Solve the #1 blind spot of static C# analyzers — runtime wiring configured in Unity scenes and prefabs.
- **Work:**
  - Promote `.prefab` / `.unity` / `.asset` references from `[UnityRefs]` summary fields into optional first-class asset nodes (or toggleable Scene/Prefab overlay) with clickable edges to attached `MonoBehaviour` scripts.
  - Parse `m_PersistentCalls.m_Calls` (`m_Target` + `m_MethodName`) in Unity YAML to emit real `EDGE_CALLBACK` edges from Inspector `UnityEvent`s to C# methods.
  - Parse `[SerializeReference]` polymorphic fields so interface/abstract-class runtime wiring is visible.

## Milestone 2: Assembly Definition (`.asmdef`) Boundaries & Cycle Detection
- **Goal:** Give Unity teams instant visibility into compile-time module boundaries.
- **Work:**
  - Discover `*.asmdef` JSON files (parsing `name`, `references`, `rootNamespace`, `includePlatforms`).
  - Map every `.cs` file to its nearest enclosing `.asmdef` (or `Assembly-CSharp` default).
  - Add an **Assembly grouping mode** in Architecture view (drawing `.asmdef` hulls instead of Louvain/directory hulls) and highlight illegal/cyclic cross-assembly dependencies in amber/red.

## Milestone 3: `ScriptableObject` Event-Channel & Shared-Data Topology
- **Goal:** Make Ryan Hipple–style decoupled `ScriptableObject` architectures readable at a glance.
- **Work:**
  - Detect subclasses of `ScriptableObject` and tag them with a distinct `SO` badge/accent.
  - In `Structs` / `Classes` view, clicking a `ScriptableObject` (or `GameEvent` channel) highlights all **Raisers / Writers** on the left and all **Listeners / Readers** on the right, including scene/prefab `.asset` instances that reference it.

## Milestone 4: `MonoBehaviour` Hot-Path & Allocation Indicators
- **Goal:** Surface per-frame performance risks directly on the spatial map.
- **Work:**
  - Badge classes that implement `Update`, `FixedUpdate`, or `LateUpdate` with a subtle `TICK` indicator.
  - Flag known Unity hot-path hazards inside `Update`/`FixedUpdate` (e.g. `GetComponent`, `FindObjectOfType`, `Camera.main`, `new ` allocations, LINQ calls, `SendMessage`) with a compact `HOT` warning pill and quick-prompt `"Audit per-frame allocations"`.

## Milestone 5: Reflection & Inspector-Aware Dead-Code Detection
- **Goal:** Eliminate false-positive "unused" flags on Unity code while catching genuinely orphaned scripts.
- **Work:**
  - Mark methods/classes referenced by `[RuntimeInitializeOnLoadMethod]`, `[ContextMenu]`, `[MenuItem]`, `Invoke("...")`, `StartCoroutine("...")`, `SendMessage("...")`, or `UnityEvent` YAML as **live entry points**.
  - Flag `MonoBehaviour` scripts with **0 prefab/scene references AND 0 `AddComponent<T>()` calls** as potential orphan scripts.
