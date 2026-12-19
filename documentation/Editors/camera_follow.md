# CameraFollow: a Play camera that follows a character

Add **CameraFollow** (Gameplay category) to the entity the player drives - usually the body with the `CharacterController` - and press
**Play**: the viewport's camera orbits around that entity and goes where it goes. Stop gives you back the editor's camera as it was.

While playing:

- **W A S D** (or the left stick) walk the character, turned by this camera: forward is always away from the camera.
- **Hold the right mouse button** and move to look around the character (it stands still while you look); **the wheel** zooms in and out.

| Property | What it does |
| --- | --- |
| `Enabled` | Off: this entity is not followed. With several enabled, the first one found is. |
| `Distance` | Meters from the point the camera looks at (the wheel changes it while playing). |
| `Height` | Meters above the entity's origin: the point the camera looks at (1.5 to 1.6 for a person's shoulders). |
| `Pitch` | Degrees, at the start of Play: negative looks down from above (-15 to -25 is a usual third-person view). |
| `Yaw` | Degrees around Y, at the start of Play: 0 puts the camera on the +Z side looking toward -Z; 180 looks toward +Z. |
| `Lag` | Seconds the camera takes to catch up with the entity (0: it moves with it rigidly). 0.1 is smooth without feeling late. |

The camera follows the position that is drawn: give the body a `RenderTransform` (Basics) and it is drawn between its last two physics
steps, so neither the character nor the camera shakes when the screen's rate is not the physics' 60 Hz.

Example: the example project's **Player Gym** (folder `Gyms`).
