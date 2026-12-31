#pragma once
// Built-in components (reflected; tools/bht generates Components.gen.cpp).
#include <vector>
#include <utility>
#include "Core/Reflection.h"
#include <string>

namespace bdg {
BCLASS(Component)
struct Transform {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Local position in metres (Y-up)")
  Vec3 position;
  BPROPERTY(Edit, Tooltip = "Local rotation, Euler angles in degrees")
  Vec3 rotation;
  BPROPERTY(Edit)
  Vec3 scale{1, 1, 1};
};

BCLASS(Component)
struct MeshRenderer {
  GENERATED_BODY()
public:
  BPROPERTY(Edit) std::string mesh;
  BPROPERTY(Edit) std::string material;
  BPROPERTY(Edit, Tooltip = "Static GI: bake its bounced light into a lightmap (Scene view: Bake GI)") bool bakeLightmap = false;
  BPROPERTY(Edit, Tooltip = "Off: never motion blurred (a first-person weapon)") bool motionBlur = true;
};

// 2D sprite (queue 2D-1, Docs/features/2d-3d.md): a picture on a quad in the object's XY plane (facing +Z, both sides
// drawn), unlit, alpha blended after the opaque 3D objects and tested against their depth. Size = image pixels /
// pixelsPerUnit times the Transform's scale. Smooth or pixel art is the image's import setting (.meta preset "pixel").
// Drawn sorted by layer, then order, then distance (far first). Read and change it from C#, Lua and Graph like any component.
BCLASS(Component)
struct Sprite {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Image file (Assets-relative): PNG, JPG. Pixel art: set the image's import preset to \"pixel\" (no smoothing)") std::string image;
  BPROPERTY(Edit, Tooltip = "Tint (white = the image as it is); alpha fades it") Color color{1, 1, 1, 1};
  BPROPERTY(Edit) bool flipX = false;
  BPROPERTY(Edit) bool flipY = false;
  BPROPERTY(Edit, Range = "1,10000", Tooltip = "Image pixels per world unit (100: a 100 px image is 1 unit wide)") float pixelsPerUnit = 100.f;
  BPROPERTY(Edit, Tooltip = "The point of the image that sits on the object: 0,0 bottom left, 0.5,0.5 centre, 1,1 top right") Vec2 pivot{0.5f, 0.5f};
  BPROPERTY(Edit, Range = "-100,100", Tooltip = "Sorting layer: a higher layer is drawn over a lower one") int32_t layer = 0;
  BPROPERTY(Edit, Range = "-32768,32767", Tooltip = "Order inside the layer: a higher number is drawn over a lower one") int32_t order = 0;
  // Sprite sheet (queue 2D-3): the image is cut into columns x rows equal cells, numbered row by row from the top left; the
  // sprite shows cell `frame` (a SpriteAnimator changes it). One cell is the sprite's size: cell pixels / pixelsPerUnit.
  BPROPERTY(Edit, Range = "1,256", Header = "Sheet", Tooltip = "Cells across (1 = the whole image)") int32_t columns = 1;
  BPROPERTY(Edit, Range = "1,256", Tooltip = "Cells down") int32_t rows = 1;
  BPROPERTY(Edit, Range = "0,65535", Tooltip = "The cell shown, counted row by row from the top left") int32_t frame = 0;
};

// One animation of a sprite sheet: the cells first..last (inclusive) played at fps.
BSTRUCT()
struct SpriteClip {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Name used by Play(\"name\")") std::string name;
  BPROPERTY(Edit, Range = "0,65535", Tooltip = "First cell") int32_t first = 0;
  BPROPERTY(Edit, Range = "0,65535", Tooltip = "Last cell (inclusive)") int32_t last = 0;
  BPROPERTY(Edit, Range = "0.1,240", Tooltip = "Cells per second") float fps = 10.f;
  BPROPERTY(Edit, Tooltip = "Start over after the last cell (off: stop on it)") bool loop = true;
};

// Plays clips on the object's Sprite while the game runs (queue 2D-3). Play("Walk") from C#, Lua or a Graph; the clip named
// in `clip` starts with the game when playOnStart is on. Not playing: the Sprite shows its own `frame`.
BCLASS(Component)
struct SpriteAnimator {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "The animations of the sheet") std::vector<SpriteClip> clips;
  BPROPERTY(Edit, Tooltip = "Clip played when the game starts") std::string clip;
  BPROPERTY(Edit, Tooltip = "Start `clip` with the game") bool playOnStart = true;
  BPROPERTY(Edit, Range = "0,10", Tooltip = "Playback speed (1 = as set in the clips)") float speed = 1.f;
  BFUNCTION(Callable) void Play(std::string name) { if (name != clip || !playing) time = 0; clip = std::move(name); playing = true; }
  BFUNCTION(Callable) void Stop() { playing = false; }
  BFUNCTION(Callable) bool IsPlaying() const { return playing; }
  float time = 0;     // not saved: seconds into the clip
  bool playing = false; // not saved
  bool started = false; // not saved: playOnStart was applied
};

// Tilemap (queue 2D-4, Docs/features/2d-3d.md): square tiles painted with a brush in the Scene view. Tiles are letters in
// 16 x 16 chunks (empty cells are "."), the palette says what each letter is. A tile is drawn like a Sprite (same layer and
// order rules, unlit) and `solid` ones become static Box2D colliders, merged into as few rectangles as possible.
BSTRUCT()
struct TilePaletteEntry {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "One character that stands for this tile in the chunks (not \".\", that is empty)") std::string symbol;
  BPROPERTY(Edit, Tooltip = "Image file (Assets-relative); a sheet with columns / rows shows one cell") std::string image;
  BPROPERTY(Edit, Range = "1,256") int32_t columns = 1;
  BPROPERTY(Edit, Range = "1,256") int32_t rows = 1;
  BPROPERTY(Edit, Range = "0,65535", Tooltip = "The cell of the sheet this tile shows") int32_t frame = 0;
  BPROPERTY(Edit, Tooltip = "Blocks bodies: part of the merged colliders") bool solid = true;
};

// 16 x 16 tiles: `rows` are written top row first, 16 characters each; chunk (x, y) covers tiles x * 16 .. x * 16 + 15 and
// y * 16 .. y * 16 + 15 (y grows up, like the world).
BSTRUCT()
struct TileChunk {
  GENERATED_BODY()
public:
  BPROPERTY(Edit) int32_t x = 0;
  BPROPERTY(Edit) int32_t y = 0;
  BPROPERTY(Edit) std::vector<std::string> rows;
};

BCLASS(Component)
struct Tilemap {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "What each letter is (paint with the Tilemap tool in the Scene view)") std::vector<TilePaletteEntry> palette;
  BPROPERTY(Edit, Tooltip = "The painted tiles, 16 x 16 per chunk") std::vector<TileChunk> chunks;
  BPROPERTY(Edit, Range = "0.01,1000", Tooltip = "World size of one tile (the object's scale multiplies it)") float tileSize = 1.f;
  BPROPERTY(Edit, Tooltip = "Tint of every tile") Color color{1, 1, 1, 1};
  BPROPERTY(Edit, Range = "-100,100", Tooltip = "Sorting layer, like a Sprite's") int32_t layer = 0;
  BPROPERTY(Edit, Range = "-32768,32767", Tooltip = "Order inside the layer") int32_t order = 0;
  BPROPERTY(Edit, Tooltip = "Solid tiles block 2D bodies while playing (static Box2D colliders, merged)") bool collider = true;
};

BENUM()
enum class LightType { Directional, Point, Spot, Rect, Tube };

BCLASS(Component)
struct Light {
  GENERATED_BODY()
public:
  BPROPERTY(Edit) LightType type = LightType::Point;
  BPROPERTY(Edit) Color color{1, 1, 1, 1};
  BPROPERTY(Edit, Range = "0,100000") float intensity = 1.f;
  BPROPERTY(Edit, Range = "0,1000", ShowIf = "type != Directional") float range = 10.f;
  BPROPERTY(Edit, Range = "1,179", ShowIf = "type == Spot", Tooltip = "Full cone angle in degrees") float spotAngle = 45.f;
  BPROPERTY(Edit, Range = "0,179", ShowIf = "type == Spot", Tooltip = "Full-brightness cone in degrees (soft edge out to spotAngle)")
  float innerSpotAngle = 30.f;
  // Area lights (GFX-4): a rect shines along -Z from a panel `width` (X) by `height` (Y); a tube lies along X.
  BPROPERTY(Edit, Range = "0.01,100", ShowIf = "type == Rect", Tooltip = "Panel width in metres") float width = 1.f;
  BPROPERTY(Edit, Range = "0.01,100", ShowIf = "type == Rect", Tooltip = "Panel height in metres") float height = 0.6f;
  BPROPERTY(Edit, Range = "0.01,100", ShowIf = "type == Tube", Tooltip = "Tube length in metres") float length = 1.5f;
  BPROPERTY(Edit, Range = "0.001,2", ShowIf = "type == Tube", Tooltip = "Tube radius in metres") float radius = 0.04f;
  BPROPERTY(Edit, Tooltip = "Short screen-space shadows where things touch (high quality and up)") bool contactShadows = false;
  BPROPERTY(Edit, Tooltip = "Shadow map. Point and spot lights: the quality tier's nearest few on screen (medium 1, high 4, ultra 8)")
  bool castShadows = true;
  BPROPERTY(Edit, ShowIf = "type == Directional", Tooltip = "God rays: the sky around the sun streaks past objects toward the camera (E-7)")
  bool lightShafts = false;
  BPROPERTY(Edit, Range = "0,4", ShowIf = "lightShafts", Tooltip = "Strength of the light shafts") float lightShaftIntensity = 1.f;
};

// Camera bookmark (queue 3-8): number key `slot` (1-9) over the scene view jumps to this view, Ctrl + key stores the
// current view here. Saved with the scene, so test zones keep fixed cameras. The object's name is the label.
BCLASS(Component)
struct CameraBookmark {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Range = "1,9", Tooltip = "Number key that jumps here (Ctrl + the key stores the current view)") int32_t slot = 1;
  BPROPERTY(Edit, Header = "View") Vec3 pivot;
  BPROPERTY(Edit, Range = "-360,360") float yaw = 35.f;
  BPROPERTY(Edit, Range = "-89,89") float pitch = -24.f;
  BPROPERTY(Edit, Range = "0.05,20000") float distance = 11.f;
  BPROPERTY(Edit, Tooltip = "Quality tier for this view (potato ... ultra); empty keeps the current one") std::string tier;
};

// Reflection probe (GI Tier 0): captures the scene around the object; objects whose centre is inside its box get
// their reflections and ambient light from it. Baked in the editor (Scene view "Bake GI"; each bake adds a bounce).
BCLASS(Component)
struct ReflectionProbe {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Size of the box it covers, centred on the object (metres)") Vec3 size{10, 4, 10};
  BPROPERTY(Edit, Tooltip = "Line reflections up with the box's walls (rooms)") bool boxProjection = true;
  BPROPERTY(Edit, Range = "0,10") float intensity = 1.f;
};

// Light probe volume (GI Tier 0-B): a grid of light probes filling a box centred on the object. Surfaces inside blend
// the nearest probes per pixel for their indirect (bounced) light. Baked with the reflection probes ("Bake GI").
BCLASS(Component)
struct LightProbeVolume {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Size of the box it fills, centred on the object (metres)") Vec3 size{10, 4, 10};
  BPROPERTY(Edit, Range = "1,16", Tooltip = "Probes along X") int32_t countX = 4;
  BPROPERTY(Edit, Range = "1,16", Tooltip = "Probes along Y (up)") int32_t countY = 2;
  BPROPERTY(Edit, Range = "1,16", Tooltip = "Probes along Z") int32_t countZ = 4;
  BPROPERTY(Edit, Range = "0,10") float intensity = 1.f;
};

// Decal (graphics GFX-14): a box that paints its material's colour and normal map onto the surfaces inside it, along its local +Z axis
// (bullet holes, dirt, paint, blood). The material gives the base colour, base map (alpha = shape) and normal map. Surfaces turned
// further than `fadeAngle` from the decal's face are left alone, so nothing stretches at edges. Drawn in `order` (higher on top).
BCLASS(Component)
struct Decal {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Material asset: its base colour, base map (alpha = shape) and normal map are painted onto the surfaces inside the box") std::string material;
  BPROPERTY(Edit, Tooltip = "Size of the box in metres; it paints along its local +Z axis (depth)") Vec3 size{1, 1, 0.5f};
  BPROPERTY(Edit, Tooltip = "Multiplies the material's colour") Color color{1, 1, 1, 1};
  BPROPERTY(Edit, Range = "0,1", Tooltip = "Opacity; scripts and the sequencer can animate it to fade a decal out") float opacity = 1.f;
  BPROPERTY(Edit, Range = "-100,100", Tooltip = "Drawing order: a higher number is painted over a lower one") int32_t order = 0;
  BPROPERTY(Edit, Range = "1,89", Tooltip = "Surfaces turned more than this many degrees away from the decal's face are not painted (no stretching at edges)") float fadeAngle = 75.f;
  BPROPERTY(Edit, Range = "0,4", Tooltip = "Strength of the material's normal map") float normalScale = 1.f;
  BPROPERTY(Edit, Range = "0,3600", Tooltip = "Seconds the decal stays before it fades out (0 = for ever)") float lifetime = 0.f;
  BPROPERTY(Edit, Range = "0,60", ShowIf = "lifetime > 0", Tooltip = "Seconds the fade at the end takes") float fadeTime = 1.f;
};

// Sky and ambient light (queue 3-4): the background of the scene view and the light it gives to every surface.
// The sun disk follows the first directional light.
BCLASS(Component)
struct Sky {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Header = "Colors") Color zenith{0.16f, 0.32f, 0.62f, 1};
  BPROPERTY(Edit) Color horizon{0.62f, 0.70f, 0.80f, 1};
  BPROPERTY(Edit) Color ground{0.20f, 0.18f, 0.16f, 1};
  BPROPERTY(Edit, Range = "0,10", Tooltip = "Scales the background and the ambient light it gives") float intensity = 1.f;
  BPROPERTY(Edit, Range = "0,10", Tooltip = "Sun disk size in degrees (0 = no disk)") float sunSize = 1.5f;
  // GFX-1: the sky follows one number, the hour. The sun, its colour and the colours above are worked out from it.
  BPROPERTY(Edit, Header = "Time of day", Tooltip = "Sky, sun and moon follow the hour below (the colours above are then ignored). Clouds need this on") bool atmosphere = false;
  BPROPERTY(Edit, Range = "0,24", Tooltip = "Hour of the day: 6 sunrise, 12 noon, 18 sunset, 0 midnight") float timeOfDay = 12.f;
  BPROPERTY(Edit, Range = "0,1", Tooltip = "Share of the sky the clouds cover (0 = none). High and ultra draw them; they shade the ground") float cloudCoverage = 0.45f;
  BPROPERTY(Edit, Range = "0,3", Tooltip = "How dense and dark the clouds are") float cloudDensity = 1.f;
  BPROPERTY(Edit, Range = "0,60", Tooltip = "Wind: metres per second the clouds drift") float cloudSpeed = 6.f;
  BPROPERTY(Edit, Range = "0,360", Tooltip = "Wind direction in degrees") float windDirection = 60.f;
};

// Water (graphics upgrades GFX-2): a rectangle of waves at the object's height, `depth` metres deep. Dynamic bodies
// in it float.
BCLASS(Component)
struct Water {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Range = "0.5,2000", Header = "Shape", Tooltip = "Metres along x") float width = 40.f;
  BPROPERTY(Edit, Range = "0.5,2000", Tooltip = "Metres along z") float length = 40.f;
  BPROPERTY(Edit, Range = "0.1,500", Tooltip = "Water below the surface: underwater fog and buoyancy reach this far") float depth = 10.f;
  BPROPERTY(Edit, Range = "0,5", Header = "Waves", Tooltip = "Crest to trough, metres") float waveHeight = 0.25f;
  BPROPERTY(Edit, Range = "0.2,200", Tooltip = "Metres between the crests of the longest wave") float waveLength = 7.f;
  BPROPERTY(Edit, Range = "0,5") float waveSpeed = 1.f;
  BPROPERTY(Edit, Range = "0,360", Tooltip = "Where the waves travel, degrees from +x toward +z") float direction = 30.f;
  BPROPERTY(Edit, Header = "Look") Color shallow{0.10f, 0.45f, 0.45f, 1};
  BPROPERTY(Edit) Color deep{0.005f, 0.05f, 0.09f, 1};
  BPROPERTY(Edit, Range = "0.1,100", Tooltip = "Metres of water that hide most of what is behind") float clarity = 4.f;
  BPROPERTY(Edit, Range = "0,5", Tooltip = "Depth in metres where the shore foam ends (0 = no foam)") float foam = 0.35f;
  BPROPERTY(Edit, Range = "0,1") float roughness = 0.08f;
  BPROPERTY(Edit, Range = "0,10", Header = "Physics", Tooltip = "1 = a body neither rises nor sinks; 2 = floats half out; 0 = no buoyancy") float buoyancy = 2.f;
  BPROPERTY(Edit, Range = "0,20", Tooltip = "How fast the water slows bodies down") float drag = 2.f;
};

// World Settings (queue 2-6): values for the whole scene on one object; the first one in the scene is used.
BCLASS(Component)
struct WorldSettings {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Header = "Fog", Tooltip = "Distance fog: far surfaces fade toward the fog colour") bool fog = false;
  BPROPERTY(Edit, ShowIf = "fog") Color fogColor{0.62f, 0.70f, 0.80f, 1};
  BPROPERTY(Edit, Range = "0,0.5", ShowIf = "fog", Tooltip = "How fast it thickens per metre (at 0.02 half is gone after 35 m)")
  float fogDensity = 0.02f;
  BPROPERTY(Edit, Range = "0,1000", ShowIf = "fog", Tooltip = "Metres from the camera before the fog starts") float fogStart = 0.f;
  BPROPERTY(Edit, Header = "Exposure", Range = "0.1,8", Tooltip = "Brightness of the whole picture, on top of the quality tier's")
  float exposure = 1.f;
};

// Post Process Volume (queue E-6, Unreal's): camera effects for the whole scene (unbound) or inside a box around
// the object (size, fading over blendRadius metres outside it). Several blend by weight in priority order.
BCLASS(Component)
struct PostProcessVolume {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Header = "Volume", Tooltip = "Applies everywhere (off: only inside the box)") bool unbound = true;
  BPROPERTY(Edit, ShowIf = "!unbound", Tooltip = "Box size in metres, centred on the object") Vec3 size{10, 10, 10};
  BPROPERTY(Edit, Range = "0,50", ShowIf = "!unbound", Tooltip = "Metres outside the box over which the effect fades out") float blendRadius = 2.f;
  BPROPERTY(Edit, Range = "0,1", Tooltip = "How much of this volume applies") float blendWeight = 1.f;
  BPROPERTY(Edit, Range = "-100,100", Tooltip = "Higher priority volumes apply over lower ones") int32_t priority = 0;
  BPROPERTY(Edit, Header = "Exposure", Range = "-5,5", Tooltip = "Exposure compensation in stops") float exposureCompensation = 0.f;
  BPROPERTY(Edit, Tooltip = "Eye adaptation: the picture's average brightness is brought to middle grey") bool autoExposure = false;
  BPROPERTY(Edit, Range = "-8,8", ShowIf = "autoExposure", Tooltip = "Most it may darken (stops)") float autoMinEV = -2.f;
  BPROPERTY(Edit, Range = "-8,8", ShowIf = "autoExposure", Tooltip = "Most it may brighten (stops)") float autoMaxEV = 2.f;
  BPROPERTY(Edit, Range = "0.1,10", ShowIf = "autoExposure", Tooltip = "How fast the eye adapts") float adaptationSpeed = 2.f;
  BPROPERTY(Edit, Header = "Bloom", Range = "0,4", Tooltip = "Times the quality tier's bloom") float bloomIntensity = 1.f;
  BPROPERTY(Edit, Header = "Lens", Range = "0,1") float vignette = 0.f;
  BPROPERTY(Edit, Range = "0,1", ShowIf = "vignette") float vignetteSmoothness = 0.5f;
  BPROPERTY(Edit, Range = "0,1", Tooltip = "Red and blue split toward the edges") float chromaticAberration = 0.f;
  BPROPERTY(Edit, Range = "0,1") float filmGrain = 0.f;
  BPROPERTY(Edit, Range = "0,1", Tooltip = "Lens flare: ghosts and a halo from the brightest parts (needs bloom: High and up)") float lensFlare = 0.f;
  BPROPERTY(Edit, Header = "Motion Blur", Range = "0,360", Tooltip = "Shutter angle in degrees (GFX-5): 0 = off, 180 = film-like. Game view only")
  float motionBlur = 0.f;
  BPROPERTY(Edit, Header = "Depth of Field", Range = "0,1", Tooltip = "0 = off; how wide out-of-focus parts blur") float dofBlur = 0.f;
  BPROPERTY(Edit, Range = "0.1,1000", ShowIf = "dofBlur", Tooltip = "Metres from the camera that are sharp") float dofFocusDistance = 10.f;
  BPROPERTY(Edit, Range = "0,100", ShowIf = "dofBlur", Tooltip = "Depth around the focus distance that stays sharp (m)") float dofFocusRange = 2.f;
  // Volumetric fog (round 6; High and up, the quality setting volumetricFog): light scattered in the air, the sun's
  // shadows cut shafts through it, point and spot lights glow in it. Height fog: thick low down, thinner above.
  BPROPERTY(Edit, Header = "Volumetric Fog", Range = "0,1", Tooltip = "Fog thickness per metre at the fog height (0 = off)") float fogDensity = 0.f;
  BPROPERTY(Edit, Range = "-1000,1000", ShowIf = "fogDensity", Tooltip = "World height (m) of the given density") float fogHeight = 0.f;
  BPROPERTY(Edit, Range = "0,2", ShowIf = "fogDensity", Tooltip = "How fast it thins out going up (0 = even everywhere)") float fogHeightFalloff = 0.2f;
  BPROPERTY(Edit, ShowIf = "fogDensity", Tooltip = "Colour of the light the fog scatters") Color fogAlbedo{1, 1, 1, 1};
  BPROPERTY(Edit, Range = "-0.9,0.9", ShowIf = "fogDensity", Tooltip = "0 = even; towards 1 the fog glows around the sun") float fogAnisotropy = 0.6f;
  BPROPERTY(Edit, Range = "8,500", ShowIf = "fogDensity", Tooltip = "Metres of fog in front of the camera") float fogDistance = 64.f;
  BPROPERTY(Edit, Range = "0,10", ShowIf = "fogDensity", Tooltip = "How strongly point and spot lights glow in the fog") float fogLightScattering = 1.f;
};

// Turns its object while the game is playing (queue 3-6): the first built-in behaviour, so play mode has
// something to run before the script hosts (M4) exist.
BCLASS(Component)
struct Rotator {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Degrees per second around X, Y and Z while playing") Vec3 speed{0, 45, 0};
};

// Greybox block (queue 3-3c): a box, stairs, ramp or cylinder built from its size, for laying out a level before
// the art exists. The pivot is the bottom centre. In the scene view's Blockout tool (B) its faces have handles:
// drag one to push or pull that face (the opposite face stays). Physics will use it as a collider (M6).
BENUM()
enum class BlockoutShape { Box, Stairs, Ramp, Cylinder };

BCLASS(Component)
struct Blockout {
  GENERATED_BODY()
public:
  BPROPERTY(Edit) BlockoutShape shape = BlockoutShape::Box;
  BPROPERTY(Edit, Tooltip = "Width, height, depth in metres (pivot at the bottom centre)") Vec3 size{1, 1, 1};
  BPROPERTY(Edit, Range = "1,64", ShowIf = "shape == Stairs", Tooltip = "Steps from the front (+Z) up to the back") int32_t steps = 6;
  BPROPERTY(Edit, Tooltip = "Project material; empty = the grey 1 m grid") std::string material;
  BPROPERTY(Edit, Tooltip = "Physics uses the block as a collider (M6)") bool collider = true;
};

// Colour grading (3-5b): the final picture through a look-up table (.cube from Resolve, Photoshop ...) and a few
// controls. The first one in the scene is used.
BCLASS(Component)
struct ColorGrading {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Optional .cube file in the project (3D table, 0..1 domain)") std::string lut;
  BPROPERTY(Edit, Range = "0,1", Tooltip = "How much of the grading shows over the original") float intensity = 1.f;
  BPROPERTY(Edit, Range = "0,2") float contrast = 1.f;
  BPROPERTY(Edit, Range = "0,2") float saturation = 1.f;
  BPROPERTY(Edit, Range = "-1,1", Tooltip = "Cool (blue) to warm (orange)") float temperature = 0.f;
  BPROPERTY(Edit, Range = "-1,1", Tooltip = "Green to magenta") float tint = 0.f;
};

BCLASS(Component)
struct Camera {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Range = "1,179", Tooltip = "Vertical field of view in degrees") float fov = 60.f;
  BPROPERTY(Edit) float nearClip = 0.1f;
  BPROPERTY(Edit) float farClip = 1000.f;
  // 2D (queue 2D-2): an orthographic camera has no perspective, the picture is the same size at every distance. Old scenes
  // have neither field and stay perspective.
  BPROPERTY(Edit, Tooltip = "Orthographic view (2D games): no perspective, objects keep their size with distance") bool orthographic = false;
  BPROPERTY(Edit, Range = "0.01,10000", ShowIf = "orthographic", Tooltip = "Half the view height in world units (5 = ten units from top to bottom)") float orthographicSize = 5.f;
  // Camera shake (E-9, Unreal's StartCameraShake): "bdg:Heavy" or a .camshake asset, times scale. Played by the
  // game (play mode); a Graph node and a script call like any Callable.
  BFUNCTION(Callable) void Shake(std::string shake, float scale) { pendingShakes.emplace_back(std::move(shake), scale); }
  std::vector<std::pair<std::string, float>> pendingShakes; // not saved: taken by play mode each frame
};

// A shake in the world (E-9, Unreal's CameraShakeSourceComponent): full strength for a camera within innerRadius
// metres, fading to nothing at outerRadius.
BCLASS(Component)
struct CameraShakeSource {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "bdg:Light / Medium / Heavy / Explosion / Handheld, or a .camshake asset") std::string shake = "bdg:Medium";
  BPROPERTY(Edit, Range = "0,10") float scale = 1.f;
  BPROPERTY(Edit, Range = "0,1000", Tooltip = "Full strength within this distance (m)") float innerRadius = 2.f;
  BPROPERTY(Edit, Range = "0,1000", Tooltip = "No shake beyond this distance (m)") float outerRadius = 20.f;
  BPROPERTY(Edit, Range = "0.1,8", Tooltip = "How the strength falls between the radii (1 = linear)") float falloff = 1.f;
  BPROPERTY(Edit, Tooltip = "Play when the game starts") bool playOnStart = false;
  BFUNCTION(Button) void Play() { ++pendingPlays; } // while playing: shakes the game camera now
  int32_t pendingPlays = 0; // not saved: taken by play mode
};

// ---- Physics (queue 6-2, Docs/architecture/physics.md). Backend-independent values only; the physics engine is
// picked per body (Simulation) and runs behind the PHI layer (Engine/Physics). Names follow Unity.
BENUM()
enum class RigidbodyType { Static, Dynamic, Kinematic, Character };
BENUM()
enum class PhysicsSimulation { Auto, Jolt, GPU }; // GPU: the L track; until then it falls back to Auto

BCLASS(Component)
struct Rigidbody {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Static: never moves. Dynamic: simulated. Kinematic: moved by its Transform, pushes others. Character: dynamic, upright")
  RigidbodyType type = RigidbodyType::Dynamic;
  BPROPERTY(Edit, Tooltip = "Physics engine for this body. Auto = the project's default (3D: Jolt)") PhysicsSimulation simulation = PhysicsSimulation::Auto;
  BPROPERTY(Edit, Range = "0.001,100000", Tooltip = "Kilograms") float mass = 1.f;
  BPROPERTY(Edit, Range = "0,10", Tooltip = "Slows moving down (air drag)") float linearDamping = 0.05f;
  BPROPERTY(Edit, Range = "0,10", Tooltip = "Slows turning down") float angularDamping = 0.05f;
  BPROPERTY(Edit, Range = "-10,10", Tooltip = "Times the project's gravity (0 = floats)") float gravityScale = 1.f;
  BPROPERTY(Edit, Tooltip = "Never turns (characters, crates that must stay upright)") bool freezeRotation = false;
  BPROPERTY(Edit, Tooltip = "Metres per second: the start velocity, and the current one while playing") Vec3 velocity;
  BPROPERTY(Edit, Tooltip = "Degrees per second around X, Y, Z while playing") Vec3 angularVelocity;
  // Pushes, applied on the next physics step (scripts: rb.AddForce(...)). Force in newtons (over the step), impulse in
  // newton-seconds (at once), torque in newton-metres.
  BFUNCTION(Callable) void AddForce(Vec3 force) { pendingForce = {pendingForce.x + force.x, pendingForce.y + force.y, pendingForce.z + force.z}; }
  BFUNCTION(Callable) void AddImpulse(Vec3 impulse) {
    pendingImpulse = {pendingImpulse.x + impulse.x, pendingImpulse.y + impulse.y, pendingImpulse.z + impulse.z};
  }
  BFUNCTION(Callable) void AddTorque(Vec3 torque) { pendingTorque = {pendingTorque.x + torque.x, pendingTorque.y + torque.y, pendingTorque.z + torque.z}; }
  Vec3 pendingForce, pendingImpulse, pendingTorque; // not saved: taken by the physics step
};

BENUM()
enum class ColliderShape { Auto, Box, Sphere, Capsule, Mesh };

// Collision shape. Without a Rigidbody the object is static level geometry. Auto: the engine picks from what is drawn
// (an exact box / sphere / cylinder for the built-in shapes and greybox blocks, the triangle mesh for static objects,
// the convex hull for moving ones, an upright capsule for characters); the choice is logged with its error.
BCLASS(Component)
struct Collider {
  GENERATED_BODY()
public:
  BPROPERTY(Edit) ColliderShape shape = ColliderShape::Auto;
  BPROPERTY(Edit, Tooltip = "Offset from the object's origin (local, metres)") Vec3 center;
  BPROPERTY(Edit, ShowIf = "shape == Box", Tooltip = "Box size (local, metres; times the object's scale)") Vec3 size{1, 1, 1};
  BPROPERTY(Edit, Range = "0.001,1000", Tooltip = "Sphere and capsule radius (metres)") float radius = 0.5f;
  BPROPERTY(Edit, Range = "0.001,1000", ShowIf = "shape == Capsule", Tooltip = "Capsule height, end to end (metres)") float height = 2.f;
  BPROPERTY(Edit, Tooltip = "Reports what enters it (OnTriggerEnter) instead of blocking") bool isTrigger = false;
};

// Surface of the object's colliders (2D and 3D). Without one: friction 0.6, no bounce.
BCLASS(Component)
struct PhysicsMaterial {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Range = "0,2", Tooltip = "0 = ice, 1 = rubber") float friction = 0.6f;
  BPROPERTY(Edit, Range = "0,1", Tooltip = "Bounciness: 0 = stops, 1 = bounces back fully") float bounciness = 0.f;
};

// 2D physics in the XY plane (Box2D): position x, y and rotation around Z.
BCLASS(Component)
struct Rigidbody2D {
  GENERATED_BODY()
public:
  BPROPERTY(Edit) RigidbodyType type = RigidbodyType::Dynamic;
  BPROPERTY(Edit, Range = "0.001,100000", Tooltip = "Kilograms") float mass = 1.f;
  BPROPERTY(Edit, Range = "0,10") float linearDamping = 0.f;
  BPROPERTY(Edit, Range = "0,10") float angularDamping = 0.05f;
  BPROPERTY(Edit, Range = "-10,10", Tooltip = "Times the project's 2D gravity") float gravityScale = 1.f;
  BPROPERTY(Edit) bool freezeRotation = false;
  BPROPERTY(Edit, Tooltip = "Metres per second") Vec2 velocity;
  BPROPERTY(Edit, Tooltip = "Degrees per second") float angularVelocity = 0.f;
  BFUNCTION(Callable) void AddForce(Vec2 force) { pendingForce = {pendingForce.x + force.x, pendingForce.y + force.y}; }
  BFUNCTION(Callable) void AddImpulse(Vec2 impulse) { pendingImpulse = {pendingImpulse.x + impulse.x, pendingImpulse.y + impulse.y}; }
  Vec2 pendingForce, pendingImpulse; // not saved
};

BENUM()
enum class Collider2DShape { Auto, Box, Circle, Capsule };

BCLASS(Component)
struct Collider2D {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Auto: a circle for spheres / round meshes, else the box around the drawn shape") Collider2DShape shape = Collider2DShape::Auto;
  BPROPERTY(Edit) Vec2 center;
  BPROPERTY(Edit, ShowIf = "shape == Box") Vec2 size{1, 1};
  BPROPERTY(Edit, Range = "0.001,1000") float radius = 0.5f;
  BPROPERTY(Edit, ShowIf = "shape == Capsule", Range = "0.001,1000") float height = 2.f;
  BPROPERTY(Edit) bool isTrigger = false;
};

// ---- Animation (queue 7-1, Docs/features/animation.md). The object's MeshRenderer names a skinned model (.gltf / .glb
// / .fbx); the Animator plays its clips, through a state machine when `graph` names an .animgraph. Events written in
// the graph reach the object's Behaviours as OnAnimationEvent(string name). ----
struct AnimatorOp { // a script call waiting for the next animation update (not saved)
  enum Kind { Play, SetFloat, SetTrigger, LayerWeight, PlayMontage, StopMontage, JumpToSection, SetNextSection };
  Kind kind = Play;
  std::string name;
  float value = -1.f; // Play: fade seconds (< 0 = crossFade); SetFloat: the value; PlayMontage: rate; StopMontage: blend out
  std::string arg;    // PlayMontage: start section; SetNextSection: the section after `name`
};

// Blend shapes of a glTF model (queue ANIM-8): one weight per morph target, listed by name (the Scene view fills the names from
// the object's model). 0 = the shape as modelled, 1 = the target fully applied; Animator clips that animate weights write here,
// scripts call SetWeight("Smile", 0.7), the Sequencer keys `values` as an array track. Works with skinned and static meshes.
BCLASS(Component)
struct MorphTargets {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "The model's blend shapes (filled from its mesh)") std::vector<std::string> names;
  BPROPERTY(Edit, Tooltip = "The weight of each blend shape, in the order of the names (0..1)") std::vector<float> values;
  BFUNCTION(Callable) void SetWeight(std::string name, float weight) {
    for (size_t i = 0; i < names.size(); ++i)
      if (names[i] == name) {
        if (values.size() <= i) values.resize(i + 1, 0.f);
        values[i] = weight;
        return;
      }
    names.push_back(std::move(name)); // not listed yet: the model may not have been seen so far
    values.resize(names.size(), 0.f);
    values.back() = weight;
  }
  BFUNCTION(Callable) float GetWeight(std::string name) const {
    for (size_t i = 0; i < names.size() && i < values.size(); ++i)
      if (names[i] == name) return values[i];
    return 0.f;
  }
};

BCLASS(Component)
struct Animator {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "State machine (.animgraph); empty = the model's clips played by name") std::string graph;
  BPROPERTY(Edit, Tooltip = "State or clip played first (empty = the graph's entry, or the model's first clip)") std::string clip;
  BPROPERTY(Edit, Range = "0,4", Tooltip = "Playback speed") float speed = 1.f;
  BPROPERTY(Edit, Range = "0,2", Tooltip = "Seconds Play() cross-fades over") float crossFade = 0.2f;
  BPROPERTY(Edit, Tooltip = "Move the object by the root joint's horizontal motion instead of playing it in place") bool rootMotion = false;
  // Script calls (C#: animator.Play("Run"), SetFloat("Speed", 3), SetTrigger("Jump")); applied on the next update.
  BFUNCTION(Callable) void Play(std::string state) { pending.push_back({AnimatorOp::Play, std::move(state), -1.f}); }
  BFUNCTION(Callable) void CrossFade(std::string state, float seconds) { pending.push_back({AnimatorOp::Play, std::move(state), seconds < 0 ? 0.f : seconds}); }
  BFUNCTION(Callable) void SetFloat(std::string name, float value) { pending.push_back({AnimatorOp::SetFloat, std::move(name), value}); }
  BFUNCTION(Callable) void SetBool(std::string name, bool value) { pending.push_back({AnimatorOp::SetFloat, std::move(name), value ? 1.f : 0.f}); }
  BFUNCTION(Callable) void SetInteger(std::string name, int32_t value) { pending.push_back({AnimatorOp::SetFloat, std::move(name), (float)value}); }
  BFUNCTION(Callable) void SetTrigger(std::string name) { pending.push_back({AnimatorOp::SetTrigger, std::move(name), 1.f}); }
  // A layer of the graph (by name) mixed in by `weight` 0..1 (7-1, part 2); a variable named in the layer wins.
  BFUNCTION(Callable) void SetLayerWeight(std::string layer, float weight) { pending.push_back({AnimatorOp::LayerWeight, std::move(layer), weight}); }
  BFUNCTION(Callable) float GetFloat(std::string name) const {
    for (auto it = pending.rbegin(); it != pending.rend(); ++it)
      if (it->kind != AnimatorOp::Play && it->name == name) return it->value;
    for (const auto& [n, v] : liveParams)
      if (n == name) return v;
    return 0.f;
  }
  BFUNCTION(Callable) bool GetBool(std::string name) const { return GetFloat(std::move(name)) != 0.f; }
  BFUNCTION(Callable) std::string CurrentState() const { return liveState; }
  // Montages (lane C, Docs/features/animation.md): a .montage on its slot over the graph, from `section` ("" = the
  // first) at `rate`; another montage on the same slot is interrupted. Events: OnMontageBlendingOut(string montage,
  // bool interrupted), OnMontageEnded(string montage, bool interrupted).
  BFUNCTION(Callable) void PlayMontage(std::string montage, float rate, std::string section) { pending.push_back({AnimatorOp::PlayMontage, std::move(montage), rate, std::move(section)}); }
  BFUNCTION(Callable) void StopMontage(float blendOut) { pending.push_back({AnimatorOp::StopMontage, {}, blendOut, {}}); } // < 0: the montage's
  BFUNCTION(Callable) void JumpToSection(std::string section) { pending.push_back({AnimatorOp::JumpToSection, std::move(section), 0.f, {}}); }
  BFUNCTION(Callable) void SetNextSection(std::string section, std::string next) { pending.push_back({AnimatorOp::SetNextSection, std::move(section), 0.f, std::move(next)}); }
  BFUNCTION(Callable) bool IsPlayingMontage() const { return !liveMontage.empty(); }
  BFUNCTION(Callable) std::string CurrentMontage() const { return liveMontage; }
  BFUNCTION(Callable) std::string CurrentSection() const { return liveSection; }
  // A notify state (by name, e.g. "HitWindow") between its Begin and End right now (lane C).
  BFUNCTION(Callable) bool IsNotifyStateActive(std::string name) const {
    for (const std::string& n : liveNotifyStates)
      if (n == name) return true;
    return false;
  }
  std::vector<AnimatorOp> pending;                         // not saved: taken by the animation update
  std::string liveState;                                   // not saved: the state playing (or faded into), while playing
  std::vector<std::pair<std::string, float>> liveParams;   // not saved: graph variables, while playing (Inspector)
  float liveFade = 0.f;                                    // not saved: cross-fade progress 0..1 (0 = not fading)
  std::string liveBlend;                                   // not saved: blend space weights ("Idle 0.25 · Walk 0.75")
  std::string liveMontage, liveSection;                    // not saved: the montage playing (newest) and its section
  std::vector<std::string> liveNotifyStates;               // not saved: notify states between Begin and End
};

// ---- IK (queue 7-1b): applied to the Animator's pose every frame while playing. Bones are found by name in the
// skeleton; targets are object ids. Feet: two-bone IK onto the ground under them (physics raycasts), the hips drop
// when a foot has to reach down. Look-at: the head (and a share on the two bones above it: an aim offset) turns to
// the target. Reach: a hand on the target (two-bone IK). Chain: FABRIK for any chain of bones. ----
BCLASS(Component)
struct AnimatorIK {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Feet stand on the ground under them (slopes, steps)") bool footIK = true;
  BPROPERTY(Edit) std::string leftFoot = "LeftFoot";
  BPROPERTY(Edit) std::string rightFoot = "RightFoot";
  BPROPERTY(Edit, Range = "0,1", Tooltip = "How far a foot reaches up or down to the ground (m)") float maxStep = 0.45f;
  BPROPERTY(Edit, Range = "0,0.3", Tooltip = "Ankle height above the sole (m); 0 = from the rest pose") float footHeight = 0.f;
  BPROPERTY(Edit, Tooltip = "Object the head looks at (empty: none)") std::string lookAt;
  BPROPERTY(Edit) std::string head = "Head";
  BPROPERTY(Edit, Range = "0,1") float lookWeight = 1.f;
  BPROPERTY(Edit, Range = "0,1", Tooltip = "Share of the turn the two bones above the head take (aim offset)") float aimSpine = 0.4f;
  BPROPERTY(Edit, Range = "5,150", Tooltip = "Largest turn towards the target (degrees)") float maxLookAngle = 75.f;
  BPROPERTY(Edit, Tooltip = "Object a hand reaches for (empty: none)") std::string reachTarget;
  BPROPERTY(Edit) std::string hand = "RightHand";
  BPROPERTY(Edit, Range = "0,1") float reachWeight = 1.f;
  BPROPERTY(Edit, Tooltip = "Last bone of a chain solved with FABRIK (empty: none)") std::string chainEnd;
  BPROPERTY(Edit, Range = "2,16") int32_t chainLength = 3;
  BPROPERTY(Edit, Tooltip = "Object the chain reaches for") std::string chainTarget;
  BPROPERTY(Edit, Range = "1,40", Tooltip = "How fast the feet and hips follow the ground (per second)") float smoothing = 14.f;
  BPROPERTY(Edit, Tooltip = "Feet turn to lie flat on slopes (the ground's normal)") bool alignFeet = true;
  BPROPERTY(Edit, Range = "0,60", Tooltip = "Largest foot tilt towards the slope (degrees)") float maxFootTilt = 35.f;
  // Joint limits for the limbs the IK bends: the angle between the two bones at the elbow / knee (180 = straight).
  BPROPERTY(Edit, Range = "0,170", Tooltip = "Smallest elbow angle (degrees): the arm cannot fold flatter than this") float elbowMin = 15.f;
  BPROPERTY(Edit, Range = "0,170", Tooltip = "Smallest knee angle (degrees)") float kneeMin = 12.f;
  // Hand placement (hands on a wall, a door handle, a ladder rung): each hand reaches for the nearest thing in front of its
  // shoulder (a physics raycast along the body's forward), or for a handle object; it fades in as the thing comes within reach.
  BPROPERTY(Edit, Tooltip = "Hands reach for walls in front of them and for the handle objects below") bool handIK = false;
  BPROPERTY(Edit) std::string leftHand = "LeftHand";
  BPROPERTY(Edit) std::string rightHand = "RightHand";
  BPROPERTY(Edit, Tooltip = "Object the left hand grips (empty: none)") std::string leftHandle;
  BPROPERTY(Edit, Tooltip = "Object the right hand grips (empty: none)") std::string rightHandle;
  BPROPERTY(Edit, Tooltip = "Hands also reach for walls found by a raycast along the body's forward") bool wallHands = true;
  BPROPERTY(Edit, Range = "0,2", Tooltip = "How far from the shoulder a wall is looked for (m); 0 = the arm's length") float handReach = 0.f;
  BPROPERTY(Edit, Range = "0,0.2", Tooltip = "Hand distance from the surface (m)") float handOffset = 0.03f;
  BPROPERTY(Edit, Range = "0,1") float handWeight = 1.f;
  float liveLeftLift = 0.f, liveRightLift = 0.f, liveHipDrop = 0.f, liveLookError = 0.f; // not saved: last frame (tests)
  float liveLeftHand = 0.f, liveRightHand = 0.f;                                          // not saved: how much each hand is placed (0..1)
  float liveLeftTilt = 0.f, liveRightTilt = 0.f;                                         // not saved: foot tilt (degrees)
};

// One bone of a ragdoll (7-1b), edited in the Animation editor's Skeleton view (Details > Ragdoll). Missing bones get
// the automatic values; "Generate" fills the list from the skeleton.
BSTRUCT()
struct RagdollBoneSetup {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Joint name in the skeleton") std::string bone;
  BPROPERTY(Edit, Tooltip = "Has a physics capsule (off: follows its parent)") bool enabled = true;
  BPROPERTY(Edit, Range = "0,0.3", Tooltip = "Capsule radius (m); 0 = from the bone length") float radius = 0.f;
  BPROPERTY(Edit, Range = "-1,120", Tooltip = "Swing limit (degrees); -1 = the ragdoll's") float swing = -1.f;
  BPROPERTY(Edit, Range = "-1,90", Tooltip = "Twist limit (degrees); -1 = the ragdoll's") float twist = -1.f;
  BPROPERTY(Edit, Range = "0,1", Tooltip = "How much physics moves this bone when blended (hit reactions)") float weight = 1.f;
};

// Ragdoll (7-1b): the skeleton goes limp — one physics capsule per bone, joints with swing / twist limits, starting
// from the current pose and velocity. Enable() (death) blends from the animation into physics over blendTime;
// Disable() blends back to the Animator; BlendTo(weight, seconds) holds any mix. Hit(bone, impulse) is a hit reaction:
// the bones under hitRoot go limp (the rest stay animated and carry them), the bone is pushed, and the pose blends back
// after hitTime. Per-bone setup (radius, limits, weight) in `bones`.
BCLASS(Component)
struct Ragdoll {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Limp now (physics drives the bones)") bool active = false;
  BPROPERTY(Edit, Range = "1,500", Tooltip = "Total mass (kg), shared by bone length") float mass = 60.f;
  BPROPERTY(Edit, Range = "5,120", Tooltip = "Joint swing limit (degrees)") float swingLimit = 50.f;
  BPROPERTY(Edit, Range = "0,90", Tooltip = "Joint twist limit (degrees)") float twistLimit = 25.f;
  BPROPERTY(Edit, Range = "0.2,3", Tooltip = "Bone thickness scale") float thickness = 1.f;
  BPROPERTY(Edit, Range = "0,2", Tooltip = "Seconds to blend between animation and physics") float blendTime = 0.2f;
  BPROPERTY(Edit, Tooltip = "Hit reactions: this bone and the ones under it go limp") std::string hitRoot = "Spine";
  BPROPERTY(Edit, Range = "0,1", Tooltip = "Hit reactions: how much physics shows") float hitWeight = 0.8f;
  BPROPERTY(Edit, Range = "0.05,3", Tooltip = "Hit reactions: seconds before blending back") float hitTime = 0.35f;
  BPROPERTY(Tooltip = "Per-bone setup (Animation editor > Skeleton > Details)") std::vector<RagdollBoneSetup> bones;
  BFUNCTION(Callable) void Activate() { Enable(); }
  BFUNCTION(Callable) void Deactivate() { Disable(); }
  BFUNCTION(Callable) void Enable() { active = true; pendingWeight = 1.f; pendingSeconds = -1.f; }
  BFUNCTION(Callable) void Disable() { active = false; pendingWeight = 0.f; pendingSeconds = -1.f; }
  BFUNCTION(Callable) void BlendTo(float weight, float seconds) {
    pendingWeight = weight < 0 ? 0.f : weight > 1 ? 1.f : weight;
    pendingSeconds = seconds < 0 ? 0.f : seconds;
    active = pendingWeight > 0;
  }
  BFUNCTION(Callable) void Hit(std::string bone, Vec3 impulse) { pendingHits.emplace_back(std::move(bone), impulse); }
  float pendingWeight = -1.f, pendingSeconds = -1.f;      // not saved: taken by the animation update
  std::vector<std::pair<std::string, Vec3>> pendingHits;  // not saved
  float liveWeight = 0.f;                                  // not saved: physics share now (0 = animation)
  float liveSpeed = 0.f;                                   // not saved: fastest bone (m/s)
  int32_t liveBodies = 0;                                  // not saved
  bool livePartial = false;                                // not saved: a hit reaction
};

// Spring bones (7-1b): tails, hair, ears, accessories. Each chain starts at `root` (which stays animated) and runs
// down the first child of every joint; the joints after the root swing behind the motion, pulled back to the animated
// pose by stiffness, slowed by damping, pulled down by gravity and pushed out of the colliders. Fixed 120 Hz steps, so
// the motion is the same at any frame rate.
BSTRUCT()
struct SpringChain {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "First joint of the chain (stays animated)") std::string root;
  BPROPERTY(Edit, Range = "0,400", Tooltip = "Pull back to the animated pose (per second squared)") float stiffness = 60.f;
  BPROPERTY(Edit, Range = "0,30", Tooltip = "Slowing (per second)") float damping = 5.f;
  BPROPERTY(Edit, Range = "0,2", Tooltip = "Share of world gravity") float gravity = 0.3f;
  BPROPERTY(Edit, Range = "0,0.3", Tooltip = "Joint radius for collisions (m)") float radius = 0.03f;
  BPROPERTY(Edit, Range = "2,32", Tooltip = "Joints in the chain, the root included") int32_t length = 8;
};
BSTRUCT()
struct SpringCollider {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Joint the capsule follows") std::string bone;
  BPROPERTY(Edit, Range = "0.01,1", Tooltip = "Capsule radius (m)") float radius = 0.1f;
  BPROPERTY(Edit, Range = "0,2", Tooltip = "Capsule length along the bone towards its child (m); 0 = a sphere") float length = 0.f;
};
BCLASS(Component)
struct SpringBones {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Chains of joints that swing") std::vector<SpringChain> chains;
  BPROPERTY(Edit, Tooltip = "Capsules the chains stay out of (body, head, legs)") std::vector<SpringCollider> colliders;
  BPROPERTY(Edit, Range = "0,1", Tooltip = "0 = the animated pose, 1 = full spring motion") float weight = 1.f;
  float liveOffset = 0.f; // not saved: largest distance of a joint from its animated place (m)
  float liveSpeed = 0.f;  // not saved: fastest joint (m/s)
};
}
