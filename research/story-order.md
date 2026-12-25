# Story order

Steam 1.53.93354. Static bytecode audit (#11), verified against cooked assets, the existing
CUE4Parse census and the build's reflected parameter layouts. Run
[`task story-audit`](../tools/README.md#the-story-audit) on the stock install to reproduce the
inventory in `local/story-audit/report.json`.

## Extraction coverage

Ten paks (five base and five stock patches) contributed 214,803 effective files, matching the
independent CUE4Parse census (#72). All 82,074 effective package headers were read, including all
797 maps. The 651 packages with names from the target list contained 4,410 exported UFunctions
and all decoded. No package or function reported an extraction gap. The independent raw byte
probe found no unconfirmed target call sites in the decoded scripts. Each of the 651 candidate
packages contained at least one call.

| Reflected callee in `/Script/Extensions` | Calls | Nonliteral `Symbol` operands |
|---|---:|---:|
| `AppSaveManager:CheckGameProgress` | 31 | 13 |
| `AppSaveManager:SetGameProgress` | 22 | 12 |
| `AppSaveManager:GetGameProgress` | 13 | 3 |
| `AppSaveManager:SetGameProgressInt` | 11 | 1 |
| `AppSaveManager:SetGameTempProgress` | 201 | 0 |
| `ScenarioActor:EvaluateExpression` | 1,119 | 3 |
| `ScenarioActor:GetProgressFlag` | 248 | 197 |
| `ScenarioActor:SetProgressFlag` | 324 | 48 |
| `ScenarioManager:SetProgressFlag` | 313 | 0 |
| **Total** | **2,282** | **277** |

All callees and parameter lists resolved. The 346 nonliteral arguments include the 277 symbols,
all 11 integer setter values and 58 context operands. Examples are `CallFunc_Array_Get_Item`
in the `Memory_e05600` map, the row member `NotifiedFlagSymbol` in
`BP_DLCKeyNotificationTrigger`, and `CallFunc_CountupFlagSymbols_ReturnValue` passed to the
integer setter in Coco's `UpdateCheckEx`. The tool leaves these expressions as written. The
Dumper-7 parameter declarations also distinguish `ScenarioActor:SetProgressFlag`'s `Guest`
from `ScenarioManager:SetProgressFlag`'s `Flag`. Treating `Guest = false` as a clear would
mislabel those calls.

## Evidence

These examples were checked by locating imported function indices and opcode/operand sequences
directly in the export bytes, separately from the expression walker. Offsets in the report count
from the start of the logical package.

| Package / function | Call and operands | Package byte |
|---|---|---:|
| `/Game/Cinematics/MemoryDen/Memory_e05600` / `ExecuteUbergraph_Memory_e05600` | `AppSaveManager:CheckGameProgress("Boss_St07_Suc", self)` | 1034617 |
| `/Game/Environment/St05_City/AssetLayout_St05` / `ExecuteUbergraph_AssetLayout_St05` | `AppSaveManager:SetGameProgress("Reached_St05", self, true)` | 28155 |
| `/Game/Cinematics/Scenario/St02_Underpass/Characters/e01500/Blueprints/BP_ScenarioFlowDiagram_e01500` / `ExecuteUbergraph_BP_ScenarioFlowDiagram_e01500` | `ScenarioManager:SetProgressFlag(self, "e01500", true)` | 7396 |
| `/Game/Cinematics/Scenario/Base02_Spa/Others/SpaMenu/Blueprints/BP_Scenario_Base02_SpaMenu` / `ExecuteUbergraph_BP_Scenario_Base02_SpaMenu` | `AppSaveManager:SetGameProgress("InSpa", self, false)` | 66392, 66677 |

The co-op pipeline also matched the per-package direct-call counts. Its import inventory alone
would say a function was referenced, without distinguishing repeated calls or their operands.
The [progress flag experiments](progress-flags.md) independently show how the world can diverge
from its story symbols after a write. For example, reaching the City can imply earlier milestones,
while an Underground reload can still spawn Oliver as an ally.

## Open

*   #12 builds the area graph from the calls, authored data and cutscene transitions. The audit
    lists serialized sites, including those on alternate branches. Native code and data-only
    condition fields have no audited bytecode call site. Indirect operands may also need their
    caller, Blueprint defaults or data tables to identify concrete symbols.
*   #13 tests area entry and the behavior of complete story sequences in the game.
