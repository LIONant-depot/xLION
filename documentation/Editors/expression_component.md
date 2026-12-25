# The Expression component

How a character feels, for its body to show. Put it on the entity that has the `Animation` component; whatever the character is doing (standing, walking, running), its tail, ears, neck and back show the mood. Without the component, or with `RELAXED`, the body is exactly as its clips have it.

## In the Inspector

| | |
|---|---|
| `Mood` | `RELAXED`, `HAPPY` (tail up, a wide quick wag), `ALERT` (tail and head up, still, ears ahead), `SCARED` (low, tail between the hind legs, ears flat), `ANGRY` (head low, tail high and stiff, ears back), `SAD` (all of it hangs) |
| `Strength` | how much of the mood shows: 0 nothing, 1 all of it |
| `Lively` | calm (0) to lively (1): how far the hips and the tail sway as it walks. 0.5: as its kind has it |
| `ShowsOn` | the parts of this body that were found: back, neck, tail, ears (read only) |

The character shows the mood in the Level view as you change it, without Play. A new mood takes about half a second to come up.

## Which bones it shows on

The parts are found from the shape of the skeleton, not from the names of its bones. While the character is selected they are drawn over it in the Level view, each in its own colour; point at one and it says what it is.

If a part is wrong, or was not found:

1. Double-click the part in the Level view. The Skeleton editor opens in its IK mode, with those bones selected in the view and in the Bone Hierarchy. (If nothing was found, open the skeleton of the character and choose the IK mode.)
2. In the Bone Hierarchy, click the IK column of the bone where the tail begins and choose **Tail from here**. For an ear, **Ear from here**; the ear on the other side comes along.
3. To say that a body has no tail there, open the same entry again on that bone: it is then not guessed again either.
4. Save and compile the skeleton. The Level view shows the new parts at once. One Undo in the Skeleton editor takes the change back.

Press `F` on the Level view's toolbar to fill the view with the selected character.

## From a game

Set `Mood` and `Strength` from a script or from the game's AI. For a try without a script:

- A `Course` asks for a mood with `~`: `~Happy 0.8; 2,0,3; ~Scared; 0,0,3`.
- A button of the player steps through a list of moods, the next one with each press: `Team=~Happy, Alert, Scared 0.5, Relaxed`.

## From the console

```
SetProperty -Scene s -Id e -Component Expression -Path Expression/Mood -Value HAPPY
GetProperty -Scene s -Id e -Component Expression -Path Expression/ShowsOn
ResourceEditorCommand -Asset <skeleton> -Cmd "SetLimbs -Setup Custom -Limbs \"Leg 1|thigh_l|foot_l|Plant;Leg 2|thigh_r|foot_r|Plant;Tail|tail_01|tail_05|Tail\""
```

`SetLimbs -Setup Custom` replaces the whole list: name the legs as well, or the body has none.
