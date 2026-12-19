"""A character that follows a physics body (Animation/FollowParent under a parent with PhysicsDynamics: the Player Gym's capsule, Lesson 5's player)
reads the parent's velocity through hasComponents<physics_dynamics> in LIONRender.dll. That DLL's own copy of the type's bit id was never synced
(SyncLocalBitIDs in xlionrender_plugin_entry.cpp listed character_controller but not physics_dynamics), so the check read a bit out of range:
an assert in Debug, an access violation now and then in Release (2026-12-19, Lesson 5's walking humanoid)."""
import time

LILY_GEOM = "28B760D85FD80001"      # a GeomSkin of the test project with its own animations (test_skinned_mesh_animation.py)
SKIN_T    = "615D479BCA3267B"


def test_a_character_following_a_physics_body_plays(level):
    body = level.new_entity()
    for component in ("Transform", "Physics", "PhysicsBodyProperties", "PhysicsColliderCapsule", "PhysicsDynamics"):
        level.ok(f"AddComponent -Scene {level.scene} -Id {body} -Component {component}")
    level.ok(f'SetProperty -Scene {level.scene} -Id {body} -Component Transform -Path "Transform/Position/Y" -After "3"')
    level.ok(f'SetProperty -Scene {level.scene} -Id {body} -Component PhysicsDynamics -Path "PhysicsDynamics/LinearVelocity/X" -After "1.5"')
    look = f"7E57F{body[-3:]}"
    level.ok(f"CreateEntity -Scene {level.scene} -Id {look} -Folder 0 -Components Transform,SkinnedMesh,Animation -Parent {body}")
    level.ok(f'SetProperty -Scene {level.scene} -Id {look} -Component SkinnedMesh -Path "SkinnedMesh/Geom" -After "{LILY_GEOM}, {SKIN_T}"')
    for path, value in (("Animation/Playing", "true"), ("Animation/FollowParent", "true"), ("Animation/MotionMatching", "true")):
        level.ok(f'SetProperty -Scene {level.scene} -Id {look} -Component Animation -Path "{path}" -After "{value}"')
    ed = level.ed
    try:
        level.cmd("Save", allow_disk=True)                # (the harness does not Play over unsaved edits; Play saves first anyway)
        ed.cmd("Play", timeout=300)
        ed.wait_play_state("Playing", timeout=300)
        time.sleep(3.0)                                   # the follower reads the falling, sliding body's velocity every frame
        assert ed.alive(), "the editor died while a character followed a physics body"
        assert ed.play_state() == "Playing"
    finally:
        if ed.alive() and ed.play_state() != "Stopped":
            ed.cmd("Stop -Keep false", timeout=120)
            ed.wait_play_state("Stopped", timeout=120)
        if ed.alive():                                    # the test project is left as it was: the two entities go, saved again
            level.cmd(f"DeleteEntity -Scene {level.scene} -Id {look}"); level.cmd(f"DeleteEntity -Scene {level.scene} -Id {body}")
            level.cmd("Save", allow_disk=True)
