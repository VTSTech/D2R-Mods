# Folder-style D2RLoader mod: install instructions

For a mod that ships its own MPQ (a folder-style mod), D2RLoader needs this
layout under the game's `mods` folder. Let `<mod>` be the mod folder name
(for example `d2rl-charm-inv`). Do not include the < > in the name.

```
Diablo II Resurrected\mods\<mod>\
|-- d2rloader\
|   `-- config\
|       `-- d2rloader.toml
|-- <mod>.mpq\
|   `-- modinfo.json
```

Steps:

1. Find the game folder (the one that contains `D2R.exe`). Open the `mods`
   folder in it (create it if needed).
2. Create the mod folder `<game>\mods\<mod>\` (pick any name).
3. Inside it, create a new `d2rloader` folder, and inside that a new
   `config` folder. Do **not** copy a `d2rloader` folder out of the
   extracted MPQ (that is not a mod folder).
4. Put `d2rloader.toml` in `<mod>\d2rloader\config\`. Add the extended
   saves setting:

   ```toml
   [d2rcore.save_format]
   mode = "extended"
   ```

   If the mod ships plugin config tomls, put those in the same
   `<mod>\d2rloader\config\` folder too.
5. Extract the mod's MPQ into a folder named `<mod>.mpq`
   (`<game>\mods\<mod>\<mod>.mpq`). The extracted MPQ does not contain
   a `modinfo.json`; create `<mod>.mpq\modinfo.json`:

   ```json
   { "name": "<mod>", "savepath": "<mod>" }
   ```

Notes:

- Do not use the global config at `<game>\d2rloader\config\d2rloader.toml`
  for this mod.
- A mod's plugin DLLs go in the mod's `d2rloader\plugins\` folder, or in
  the global `<game>\d2rloader\plugins\` folder for a global install.
- `savepath` is `"<mod>"`: Because this mod uses the extended save
  format, characters and saves created with the retail format will not
  load in it.
- This process is only required if you use *other* mods/plugins that create an inventory. Retail saves/this plugin work just fine if this is the only mod/plugin you are using that creates an inventory. The built in 'shared stash' offered by D2RLoader does not count as a 'created inventory' in this context. That also works just fine.
