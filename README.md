# xLION

xLION is LIONant's game engine and editor: a Vulkan renderer, an entity-component-system runtime with physics and animation, a resource
pipeline that compiles assets with one plugin per asset type, and a level editor to build and play games.

- **Start here:** [documentation/getting_started.md](documentation/getting_started.md) - clone, build, and open the example project.
- **The example project:** configuring the build clones [example.lionprj](https://github.com/LIONant-depot/example.lionprj) next to
  the engine; the editor opens it when no other project is named. It holds a small playable game (Soccer) and only assets anyone may use.
- **Manuals:** [documentation/](documentation/) (the editor's command line, saving, transform hierarchy, resource groups, ...).
- **Platform:** Windows with Visual Studio 2022. A headless Linux build exists for CI ([documentation/Linux](documentation/Linux)).

## Repository layout

| Folder | What it is |
|---|---|
| `source/` | the editor and the engine's own code |
| `dependencies/` | a link to `example.lionprj/Cache/dependencies`: the libraries the engine is built from (made by the first configure) |
| `plugins/` | a link to `example.lionprj/Cache/Plugins`: one plugin per asset type, each with its compiler (made by the first configure) |
| `example.lionprj/` | the example project (its own repository, cloned by the first configure) |
| `documentation/` | user manuals |

## Licence

MIT - see [LICENSE](LICENSE).
