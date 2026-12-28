# The Seat component

Where a person sits on an animal. Put it on the animal itself, the entity with its Animation, or on a child of it. That is all it needs: the place on the back, its height and how far the legs have to open are measured from the animal's skin, and the person's own size from theirs. No riding animation is needed.

## In the Inspector

| | |
|---|---|
| `Name` | optional: a character asked for it by name rides this one |
| `Along` | where on the back it is: 0 over the hips, 1 where the front legs hang from it |
| `Offset` | metres from the skin there: X to the animal's left, Y out of its back (how thick a saddle is), Z toward its head |
| `Turn` | degrees the rider is turned on it |
| `Joint` | the joint it goes with; empty: the one of the back it is over |
| `Rider` | who sits there now (read only) |
| `Riders` | which characters of the level can ride it (read only) |
| `Sides` | whether there is room to stand on each side of the animal (read only) |

## Who can ride it, before you press Play

Select the Seat's entity and look at the Level view. A green ring shows the place and an arrow the way the rider faces, and one of the level's characters sits there as it will in the game. Click the ring to see the next one. When nobody can ride it, the view says why.

On both sides of the animal the view shows where the rider will stand to get on and off, and the way they take up. A place is green when there is room to stand, and red when something is in the way: a wall, a step, a hole. `Sides` says the same in words.

## Two on one animal

Put a second Seat on a child of the animal, with a `Name` and an `Along` of its own, closer to the hips for one who sits behind. Each seat has its own rider. The one who sits foremost steers; the others ride along, whatever their sticks ask. While somebody gets on or off, the animal stands still for them.

## In the game

`Locomotion.Action` takes `Ride` (the nearest seat), `Ride <Name>` and `GetOff`, from a script, the player's keys or the console alike. The rider goes where the animal goes, in every picture, with an upright back. In the fastest gait they stand up a little over the seat and lean forward, and their legs take the animal's movement.

While the rider asks to go somewhere, with its stick or its course, the animal goes there: at its own walk when the rider asks for a walk, at its next faster gait for a run (a trot, for a horse). Hold the run straight ahead for a moment and the animal goes over into its fastest gait. When the rider stops asking, the animal stops, and can be asked to go somewhere itself.

`Ride` walks the rider to the nearer side of the animal. There they lay their hands on its back, push up, take one leg over and sit down. `GetOff` is the way back, on the side they came from if there is room to stand, else on the other side. With no room on either they stay up, and the log says so. The animal stands still meanwhile, and gives a little under the rider's weight.

If the animal is hit, or `GetOff` is asked for, while the rider is still low on the way up, they go back down and stand beside it. Later in the climb they sit down first; asked to get off, they then do.

A light push leaves the rider in the seat. A hard one throws them off, and they fall on at the speed they were riding, land, and get up. When the animal itself falls, its rider comes off it too. An animal that has lost its rider slows down and stands. For this the rider needs a `Ragdoll`; so does an animal that should be able to fall. A rider without one simply lets go when the animal falls.
