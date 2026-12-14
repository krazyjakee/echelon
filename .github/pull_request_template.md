## What this changes



## How it was tested

- [ ] `build.bat` succeeds
- [ ] `tests\run.bat` passes
- [ ] Tried in the game (which build?):

## Checklist

- [ ] New or changed `;@` text in the mod's `.ini` is translated in its `.lang`
- [ ] Every setting not marked `restart` takes effect through `ConvictionReload`
- [ ] Every setting marked `solo` does nothing while `kit::InCoopSession()` is true
- [ ] `VERSION` bumped if this should be released (patch: fixes, minor: new settings or features, major: breaking changes)
- [ ] Release notes in `docs/releases/v<VERSION>.md` (optional)
