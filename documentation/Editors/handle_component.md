# The Handle component

Where a character takes hold of a thing: a button, a door's handle, the bail of a bucket, the place a cup is put on. Put it on an entity at that spot, usually a child of the thing. That is all the thing needs: no animation, no pose, no list of characters. A person uses it with a hand; an animal with its mouth; an animal with a tail that is long enough also with that.

## Where to put it

- The entity's place is where the hand closes.
- Its blue arrow (+Z) points out of the thing, toward the one who uses it. On a bucket's bail it points up.
- Its green arrow (+Y) runs along the bar that is held.

## In the Inspector

| | |
|---|---|
| `Kind` | `PRESS`: a finger pushes it. `HOLD`: the hand closes round it and stays; a door or a drawer (a body on a `PhysicsJoint`) is opened, or closed when it is open. `TAKE`: the thing is picked up and carried. `PLACE`: where a carried thing is put down. `HANG`: a branch or a bar over its head, that an animal leaps at and hangs from by its tail |
| `Name` | optional: a character asked for it by name comes from anywhere |
| `Thick` | how thick it is there, in metres: a broom's stick 0.03, a cup 0.08 |
| `UsedBy` | which characters of the level can use it as it is now, and with what; for the others, why not (read only) |

## Who can use it, before you press Play

Select the Handle and look at the Level view:

- The bar is drawn with its thickness, and an arrow shows the side it is offered to.
- A body in one colour stands at it and does it: one of the characters of your level, with its hand, mouth or tail. Green: it gets there. Red: it does not, and a line shows what is missing.
- On the ground there is a mark for every character that has something to reach it with, where it would stand and which way it would face. Point at a mark and it says who, and why not; click it to see that one doing it.
- A line on the ground is the way it walks there, round what stands between. When there is no way, the picture is red and says `no way to it`.

Move or turn the Handle and the picture follows. It is what the game does: the same place to stand and the same reach. The ground is found from the colliders of the level, so a character that you placed a little over the floor is judged as it will stand. What it does not look at: walls and furniture in the way of the body while it reaches. `F` brings the view to the Handle and the one who uses it.

## From a game

A character is asked through its `Locomotion`'s `Action`:

| | |
|---|---|
| `Use Lever` | walks to the Handle called Lever and uses it; `Use` alone takes the nearest |
| `Put`, `Put Shelf` | puts down what it carries: before itself, or on the `PLACE` called Shelf |
| `Drop` | lets it fall |
| `UseTail Bucket`, `PutTail`, `DropTail` | the same with the tail, whatever the hands or the mouth are doing |
| `UseTail Branch` | with a `HANG` handle called Branch: walks under it, turns its back, leaps and hangs from it by the tail. `DropTail` lets go |

The hand or the mouth stays on it for as long as the action is asked for. On its way it goes round what stands between, with room for its own body: a horse takes a corner wider than a fox, and walks slower where it is tight. It steps over what is fixed and low, walks up a ramp, goes round loose things that its feet would kick, and pushes a door open when there is no other way. There is nothing to set. The player's stick is not touched by this.

When something is out of reach, or there is no way to it, the character says so in the log and does nothing. `On` and `Count` on the Handle say whether a hand is on it and how often one has been.

A tail takes hold of a thing whose handle is free on its far side: a bail, a door's handle, a branch. A short tail with few joints only hooks: a stick that lies on the floor is refused.

## A branch to hang from

Put a Handle of the kind `HANG` in the middle of the branch, with its green arrow along it, and give `Thick` the branch's thickness. There is no animation to make for it: the animal leaps as high as this branch needs, its tail goes round it, and from then on its body hangs by it and swings, from the leap it made and from anything that pushes it. When it lets go, it falls with the speed it had, turns over in the air and lands on its feet.

The animal needs a tail that goes far enough round the branch, and a `Ragdoll` that yields: that is the body that swings. The branch must be nearly level, higher than the animal hangs long, and not higher than it can leap. Select the Handle and the Level view shows the animal hanging from it, with the leap as a dashed line; when it cannot, the line under `UsedBy` says why, and from which height to which it could.

## From the console

```
GetProperty -Scene s -Id e -Component Handle -Path Handle/UsedBy
SetProperty -Scene s -Id e -Component Handle -Path Handle/Thick -After 0.03
```

`UsedBy` is found as the Level view draws the level. The first answer after a change may be the old one: ask again a moment later.
