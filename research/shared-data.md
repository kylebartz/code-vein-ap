# Underground preview shared data

The [catalog contract](../data/README.md) defines the shared identities and generator outputs
for the three consumers. #73 used the #9 live journal evidence on Steam 1.53.93354 and checked
the corresponding article paths against the #72 census. See [checks-rcu.md](checks-rcu.md)
for the actor names and vanilla counts, [pickups.md](pickups.md) for the two Awake MJ018
events, and [locations.md](locations.md) for the census method.

`St02_Underpass_GameBP.BP_FieldTriggerItem_Add4` and
`St02_Underpass_GameBP.FieldTrigger_Item_UC4` both give the same article. The latter can leave
the already-set article flag unchanged. Each commits a separate placement hold record.
Preview data assigns one check to each placement and one item ID to the shared article.
The first chest uses `St02_Underpass_GameBP.BP_ItemBox2_1139`, Oliver uses `Boss_St02`,
and the optional coin uses `St02_Underpass_GameBP.FieldTrigger_Item_C11_12`.

Offline tests drive the generator CLI, including reordered inputs, invalid IDs and
references, and the two separate Awake representations. Preview access rules leave every
active check reachable from the starting region. The [static story audit](story-order.md)
records the area and the post-boss transition separately. Full reachability and the
in-game behavior of a generated seed remain with #77 and #79.
