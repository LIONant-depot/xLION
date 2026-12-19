"""A resource reference is never set to an EVEN instance guid: a resource guid is odd, and an even value is a pointer in memory. Set from the
console (or the Inspector's text) it made the render read through it - a Mesh/Geom set to E7A0000000001004 killed the editor in RenderScene
(0xC0000005, 2026-12-19). It is refused like a bad number; a file's even guid is already read as unassigned (my_properties.h)."""
import time

POLICE_STATION_INSTANCE_EVEN = "5E1CE0A110000002"        # any even value: no resource has one


def test_an_even_resource_guid_is_refused(level):
    e = level.new_entity()
    level.ok(f"AddComponent -Scene {level.scene} -Id {e} -Component Transform")
    level.ok(f"AddComponent -Scene {level.scene} -Id {e} -Component Mesh")
    reply = level.cmd(f'SetProperty -Scene {level.scene} -Id {e} -Component Mesh -Path Mesh/Geom -After "{POLICE_STATION_INSTANCE_EVEN}, E5359948C52D26D1"')
    assert reply.strip(), "an even resource guid was taken without a word"
    time.sleep(2.0)                                           # frames are drawn: the editor is still there, the Mesh names nothing
    described = level.describe(e)
    assert POLICE_STATION_INSTANCE_EVEN not in described.upper(), described
