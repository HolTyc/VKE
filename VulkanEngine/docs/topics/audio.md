Sounds from `.wav`, `.mp3` and `.flac` files.

```cpp
audio().play("assets/hit.wav", 0.8f, 1.1f);   // once: file, volume, pitch
audio().playAt("assets/hit.wav", entity().worldPosition());
audio().playAt("assets/button.wav", entity().worldPosition(), 0.6f, 1.f, 10.f);
```

`playAt(clip, position, volume = 1, pitch = 1, range = 20)` plays once at a fixed world position. Moving or destroying the entity that triggered it leaves the sound in place. The primary camera is the listener. In 2D only X and Y count.

The range must be positive, in world units. The sound plays at full volume for the first 5% of the range, then fades linearly to silence at the edge. For a button with range 10, the fade starts at 0.5 units and ends at 10.

Use an audio component for sounds that follow an entity, loop or need a stop button.

```json
"audio": {"clip": "assets/music.mp3", "volume": 0.4, "loop": true, "playOnStart": true}
```

`"spatial": true` makes a sound quieter with the distance from the camera, up to `range`. From a script use `play()`, `stop()` and `playing()` of `vke::AudioSourceComponent`.

`"persistent": true` is for music. It goes on where it is when the next scene has a persistent source with the same clip, also after a restart, and ends with a scene that has none. So every scene lists the music it wants, and may give it another `volume`. A pause does not stop it either.

```json
{"name": "Music", "audio": {"clip": "assets/night.wav", "volume": 0.3, "loop": true, "persistent": true}}
```

Tests run without a sound device. `vke play --json` lists every sound that was played with its time.
