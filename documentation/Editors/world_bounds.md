# WorldBounds: what happens to things that fall out of the level

A body that leaves the floor, such as a ball that rolls off an edge or a player who walks off one, would otherwise fall forever. Add
**WorldBounds** (Physics category) to any one entity of the level and set how far down things may fall:

| Property | What it does |
| --- | --- |
| `FallLimit` | A world height (Y, meters). A moving body that falls below it is handled as follows. |

- **A character** (an entity with a `CharacterController`) is **put back where it was when Play started**, standing still. Its
  camera (`CameraFollow`) follows it there.
- **Any other moving body stops where it is**, below the level and out of sight. It is not put back: a crate that reappears in the
  middle of the scene is more surprising than one that is gone.

A level without a WorldBounds uses **-50**. Set it a few meters below your lowest floor so a player who falls is back quickly: the
example's levels use **-10**.

Walls keep things in better than a fall limit does. The example's levels have a low marble **edge** round their floors: balls and
debris stop against it, and the player cannot walk off.

Example: every level of the example project with things that roll or walk. Open its **World Bounds** entity and its four **Edge** walls.
