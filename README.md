<p align="center">
    <img src="thumbnail.png" width="512" alt="GRAD Quick Slot Interrupt">
</p>

<p align="center">
    <a href="https://reforger.armaplatform.com/workshop/7564ACE8CEDD1F2A">
        <img src="https://img.shields.io/badge/Workshop-Arma%20Reforger-orange.svg?style=flat-square" alt="GRAD Quick Slot Interrupt on the Workshop">
    </a>
    <a href="https://www.bohemia.net/community/licenses/arma-public-license">
        <img src="https://img.shields.io/badge/License-APL-red.svg?style=flat-square" alt="GRAD Quick Slot Interrupt License">
    </a>
</p>

# GRAD Quick Slot Interrupt

## Summary
GRAD Quick Slot Interrupt is a mod for Arma Reforger that lets you correct a wrong quick slot press: the last key you press wins, even while another item is still being drawn.

In the unmodded game, a second key press during a weapon switch is ignored. If you hit 3 instead of 1, you have to wait until the pistol is out before you can switch back.

## Features
- Works for weapons, grenades and gadgets (bandage, compass, ...) on the quick bar, also for items in a pouch or backpack
- Any number of corrections in a row
- A gadget pressed by mistake is cancelled when you press a weapon
- If you press a gadget right after a wrong weapon, you keep the weapon you had
- Flares and mines no longer block a gadget that you press while they are being drawn
- Not a faster way to switch weapons: the new weapon still plays its full draw animation
- No settings, no dependencies

## What stays the same
- Quick slots in vehicles and turrets
- Key presses while an item is being used, e.g. while bandaging
- Items the game takes out by itself

## Good to know
- The mod has to be loaded on the server. Players download it when they join.
- A flare uses the weapon slot of the pistol. Once it is drawn, the pistol key selects the flare.
- After a flare or mine was fully drawn and you switched to another weapon, the game puts that weapon away as soon as you take a gadget. This also happens without the mod.
- A launcher is only drawn directly from the rifle. From a pistol, a grenade or empty hands, the character takes the rifle first. This also happens without the mod.
- Tested with Arma Reforger 1.9.0.42, hosted and on a dedicated server. Not tested together with other mods that change the quick slots.

## For modders
Everything is in [one script](Scripts/Game/QSI/QSI_SCR_CharacterInventoryStorageComponent.c), its header comment explains how a switch is redirected. These classes are modded:
- `SCR_CharacterInventoryStorageComponent` (`UseItem`)
- `SCR_QuickslotEntityContainer` (`ActivateContainer`)
- `SCR_InvEquipCB` (`OnComplete`)

Only key presses on the quick bar are redirected. Scripts that call `UseItem` themselves get the vanilla behaviour.

## Links
- Workshop: https://reforger.armaplatform.com/workshop/7564ACE8CEDD1F2A
- Discord: https://discord.com/invite/ZDqp45q
- Website: https://gruppe-adler.de/home
- Forum: https://forum.gruppe-adler.de

## License
GRAD Quick Slot Interrupt is licensed under the [Arma Public License (APL)](https://www.bohemia.net/community/licenses/arma-public-license).
