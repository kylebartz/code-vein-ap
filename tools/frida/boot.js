// From game start to a loaded save without touching the menus: closes the logo screen, chooses
// Offline and Continues (the most recent save; restore a save set first to choose which). The
// same calls the menus make; the co-op mod's auto_continue (research/prior-art.md) found the path.
// AppSaveManager:Load alone is not enough: Load(1) at the title played the new-game intro.
//   -P '{}'                 Offline, then Continue
//   -P '{"online": true}'   Online instead. Don't, with a mod or Frida attached (AGENTS.md).
// Attach as soon as the game process exists. Prints "in the world" once the player character
// receives calls; gives up after 120 s.
/* exported main */
function main(params) {
  const mode = params.online ? 0 : 1; // EAppNetworkMode: Online 0, Offline 1
  const t0 = Date.now();
  const secs = () => ((Date.now() - t0) / 1000).toFixed(1);
  let state = "title",
    creditClosed = false,
    decidedAt = 0,
    done = false;

  ue.watch("TitleCreditUIComponent", "TitleMenuUIComponent", "BP_Player_C");
  console.log("boot: waiting for the title screen");
  ue.onTick(() => {
    if (done) return;
    if (ue.seen("BP_Player_C")) {
      done = true;
      return console.log(`boot: in the world ${secs()} s after attaching`);
    }
    if (Date.now() - t0 > 120000) {
      done = true;
      return console.log(`boot: not in the world after 120 s (state ${state}), giving up`);
    }
    const credit = ue.seen("TitleCreditUIComponent");
    if (credit && !creditClosed) {
      creditClosed = true;
      ue.callNow(credit, "BaseUIComponent:Close", { bAborted: false, bForced: true });
      console.log(`boot: logo screen closed at ${secs()} s`);
    }
    const menu = ue.seen("TitleMenuUIComponent");
    if (!menu) return;
    // Press Any Key resets the network mode, so decide again if nothing loads within 10 s.
    if (state === "title" || (state === "decided" && Date.now() - decidedAt > 10000)) {
      ue.callNow(menu, "TitleMenuUIComponent:SetSelectedAppNetworkMode", { InMode: mode });
      ue.callNow(menu, "TitleMenuUIComponent:RequestAppNetworkModeDecision");
      state = "decided";
      decidedAt = Date.now();
      return console.log(`boot: ${mode ? "Offline" : "Online"} chosen at ${secs()} s`);
    }
    if (
      state === "decided" &&
      ue.callNow(menu, "TitleMenuUIComponent:IsEnableContinue").ReturnValue
    ) {
      const saves = ue.defaultObject("AppSaveManager");
      const latest = ue.callNow(saves, "AppSaveManager:GetContinueSlotIndex", {
        WorldContextObject: menu,
      }).ReturnValue;
      console.log(`boot: Continue would load slot ${latest}`);
      ue.callNow(menu, "BP_TitleMenuUIComponent_C:RequestContinue");
      console.log(`boot: Continue at ${secs()} s`);
      state = "loading";
    }
  }, 500);
}
