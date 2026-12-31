Games for 2 to 8 players over the network, with tests that run all of them.

One player hosts, the others join with a 6-digit PIN on the same network, or with `host:port`. Every computer runs the whole game. For each entity exactly one of them decides, the others show a copy.

| What | Who decides |
| --- | --- |
| A prefab spawned with `spawn()` | The player who spawned it: characters, bullets |
| Entities of the scene file | The host: score, doors, pickups |
| Which scene is played | The host: `loadScene()` takes everyone along |

**Make something networked** by adding `"network": {}` to the top entity of its prefab, or to the scene entity.
Then the position, `VKE_SYNC` values, `setActive()`, creation and destruction follow for everyone, also for players who join later.

```cpp
#include <vke/Network.hpp>
#include <vke/Script.hpp>

class Hero : public vke::Script {       // on the root of prefabs/Hero.prefab, with "network": {}
public:
    int health = 3;                     // written by the owner, readable everywhere
    void onFixedUpdate(float) override {
        if (!mine()) return;            // a copy: show it, never move or change it
        body()->velocity.x = input().axis("move_x") * 5;
    }
    void onRequest(uint8_t player, const std::string& what) override {
        if (what == "hit") --health;    // runs only where the hero is mine
    }
    VKE_SCRIPT(Hero, VKE_SYNC(health))
};

class Match : public vke::Script {      // on a scene entity with "network": {}, so the host owns it
public:
    int coins = 0;
    void onStart() override {           // every player spawns a hero of their own
        spawn("prefabs/Hero.prefab", {network().peerId() * 2.f, 0, 0});
    }
    void onRequest(uint8_t player, const std::string& what) override {
        if (what == "coin") ++coins;
        if (what == "again") loadScene("scenes/main.scene");
    }
    void onUpdate(float) override {
        if (input().pressed("again")) request(entity(), "again"); // works for the host and for guests
        drawText("Coins " + std::to_string(coins), {.5f, 0});
    }
    VKE_SCRIPT(Match, VKE_SYNC(coins))
};
```

- `request(target, "text")` asks the owner of `target`, whoever that is. Hits, pickups and buttons go through it.
- Contacts are reported on every computer. Let one decide: `if (!mine()) return;` in the coin's `onTriggerEnter`.
- `entity().get<vke::NetworkComponent>()->owner` is the player number, for colors and scores. The host is 0.
- `VKE_SYNC` takes float, int, bool, vec3, string and EntityRef. Everything else stays local, such as sprite colors
  changed later. Derive looks and sounds from synced values on every computer.
- A copy starts as the owner's entity is at that moment, children included. Later only the top entity's transform and
  `VKE_SYNC` values follow. So do not take a "full size" from a child in `onStart` when the owner animates it.
- Copies have kinematic bodies and no active camera. Only the owner may destroy an entity.
- Players enter with `network().host()`, then `network().pin()`, and `network().join("123456")`. Joining takes a
  moment: watch `network().state()`, `inSession()`, `peers()` and `failReason()`.
- When the host leaves, `inSession()` turns false. Everyone keeps what they own and the scene.
- `vke check` warns about synced values without a network component and about scripts that ignore `mine()`.

## Tests with several players

```cpp
#include <vke/Test.hpp>

VKE_TEST(BothArePlaying, players = 2) {     // this body runs once per player, in step
    load();
    if (player() == 0) network().host();
    run(.1f);
    if (player() == 1) network().join("123456"); // in tests this is always the PIN
    run(3 - time());                        // meet at the same moment
    int heroes = 0;
    for (auto& e : scene().entities()) heroes += e->name == "Hero";
    expect(heroes == 2, "two heroes, not " + std::to_string(heroes));
}
```

`vke test --delay 150 --loss 5` adds 150 ms to every message (one way) and drops 5% of them, the same ones on each run.
Leave about a second between a change and checking it on another computer. `disconnect(false)` pulls the cable: the others
notice after 6 seconds. A crash, hang or failed `expect` of one player ends the test and names the player.
The `fireflies` template is a complete game built this way, with a menu, rematches and tests.
