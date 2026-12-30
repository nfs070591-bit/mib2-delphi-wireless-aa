# PhoneServer patch definition (no VW bytes shipped as a file)

This is the **only** change to a VW binary. It is published as a *description* — an offset and the
replacement bytes — which you apply to **your own** stock `PhoneServer`. No VW file is distributed.

## What it does

It replaces the prologue of the function that returns the "enabled Bluetooth profiles" bitmask with a
small stub that simply returns `0x427`. That switches on the **SPP** profile the Bluetooth → Wi-Fi
handover needs. The file size does **not** change (8 bytes replaced in place).

## Reference unit (MST2_EU_VW_P0231D, PhoneServer size 3412960)

```
Offset : 0x196358
Before : 10 40 2D E9 30 D0 4D E2      ; push {r4, lr} ; sub sp, sp, #0x30
After  : 27 04 00 E3 1E FF 2F E1      ; movw r0, #0x427 ; bx lr   (return 0x427)
```

The "after" bytes are a standard ARM `return 0x427` — our own instructions, not VW code.

## Apply it (your own file)

1. Verify the 8 bytes at the offset match "Before" exactly. If they don't, your firmware is a
   different train — do **not** patch; find the right offset first (below).
2. Replace them with "After". Keep the file size identical.
3. A tiny helper that does exactly this, with a firmware check, is in `karte_fertigmachen.py`.

## Porting to another firmware train (e.g. P0876D)

The offset differs per train. To find it:

1. Disassemble your stock `PhoneServer`.
2. Locate the function that computes/returns the enabled-profiles bitmask (follow the code that
   builds the profile mask around the BT init / SDP registration; the stock prologue is the usual
   `push {r4, lr}` / `sub sp, sp, #imm`).
3. Overwrite its prologue with `movw r0, #0x427 ; bx lr` (`27 04 00 E3 1E FF 2F E1`).
4. Confirm size unchanged and test with the self-heal + kill-switch in place.
