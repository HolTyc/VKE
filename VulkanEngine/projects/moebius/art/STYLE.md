# Style

Painted toys in a clean toy lab: round, chunky, friendly.

- **Shapes:** soft bevels everywhere, big heads and feet, no thin details.
- **Paint:** flat colors with contact shading baked into the vertices. No image
  textures on models.
- **Light:** whatever glows is a separate mesh with the `glow` shader.

| Color | Use |
| --- | --- |
| Amber `F4B942`, orange `E8963A` | The robot and everything it may touch |
| Cream `F3E9D2` | Portal walls and moving parts |
| Slate `4A5068`, ink `2A2D3E` | Joints, frames, walls without portals |
| Mint `5CF2C4` | First portal, "on", awake |
| Pink `FF5FA8` | Second portal, "off", closed |
| Violet with pink bubbles | Slime. Do not touch. |

Models face +Y in Blender, have their origin where they turn or stand, and use
meters. Every robot part is one mesh with its origin in its joint.
