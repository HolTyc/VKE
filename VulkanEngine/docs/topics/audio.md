Sounds from `.wav`, `.mp3` and `.flac` files.

```cpp
audio().play("assets/hit.wav", 0.8f, 1.1f);   // once: file, volume, pitch
```

```json
"audio": {"clip": "assets/music.mp3", "volume": 0.4, "loop": true, "playOnStart": true}
```

`"spatial": true` makes a sound quieter with the distance from the camera, up to `range`. From a script use `play()`, `stop()` and `playing()` of `vke::AudioSourceComponent`.

Tests run without a sound device. `vke play --json` lists every sound that was played with its time.
