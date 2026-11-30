# Offset Maker

An offline editor for hand grip offsets: how the hand sits on an ordinary object that ROCK holds in Fallout 4 VR. It shows the object and the hand in a 3D view, lets the hand be placed and posed on it, and exports the offsets ROCK uses.

**A personal tool.** The author will not release it on Nexus Mods, so do not expect it there: what is in this repository is all that is provided, with no packaged release and no support, and you use it at your own risk.

## What is here

| Path | Contents |
| --- | --- |
| `src` | The editor |
| `mcp` | An MCP server over the running editor, and the grip authoring rules it supplies |
| `tools` | Scripts that prepare the catalog, collect and export offsets, and start the editor |
| `data/approved-grab-offsets` | Offsets authored in the editor |
| `data/in-game-grab-offsets` | Offsets saved in game |
| `data/default-grab-offsets.json` | The combined set ROCK ships as its built-in defaults |
| `poses` | The accepted reference pose |

No game files are in this repository. The tool reads them from your own installation.

## Building and running

It is a Windows Qt application built with CMake and Ninja. [AGENTS.md](AGENTS.md) lists what the build needs: a NifSkope source checkout, Qt from MSYS2 UCRT64, and the ROCK and FRIK sources, each named in your own `CMakeUserPresets.json`, plus the environment variables the application reads at runtime.

```powershell
cmake --preset custom-fast
cmake --build build-fast
.\OffsetMaker.cmd
```

## Credits

- The **NifSkope team**, whose NIF model and renderer code this tool builds on.
- **RollingRock** and the FRIK contributors, whose hand rig the editor poses.
- The **Qt Project**.

## License

[Personal Mod License](LICENSE). You may reuse its code in your own mods and tools; you may not release it or bundle it into your own mod, mod list or pack without the author's explicit permission. Code built from NifSkope stays under NifSkope's own license.
