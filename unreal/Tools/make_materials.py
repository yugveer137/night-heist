# Makes the two materials Night Heist uses in Unreal:
#   /Game/Heist/M_Heist    - everything solid: walls, floors, furniture, officers, treasure, your gun
#   /Game/Heist/M_HeistFx  - the see-through sight cones on the floor
#
# Run it from the Unreal editor (Tools > Execute Python Script) or from Terminal:
#   UnrealEditor-Cmd NightHeist.uproject -run=pythonscript -script=Tools/make_materials.py
#
# The web game paints its floors and walls with little patterns (floorboards, tiles, bricks...)
# worked out in a shader. SHADE below is that same shader, moved over to Unreal.

import unreal

mel = unreal.MaterialEditingLibrary
eal = unreal.EditorAssetLibrary
FOLDER = '/Game/Heist'

SHADE = r'''
struct FHeist {
  float hash(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }
  float noise(float2 p) {
    float2 i = floor(p), f = frac(p); f = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(hash(i), hash(i + float2(1.0, 0.0)), f.x), lerp(hash(i + float2(0.0, 1.0)), hash(i + float2(1.0, 1.0)), f.x), f.y);
  }
  float gmod(float x, float y) { return x - y * floor(x / y); }
};
FHeist h;
float3 vPos = float3(WPos.x, WPos.z, WPos.y) * 0.01;   // back to the game's own units: x, up, z
float m = UV.x;
float3 base = Col;
float kind = 0.0;                                      // 0 lit, 1 glowing, 2 the gun in your hand
if (m > 8.5 && m < 9.5) { kind = 1.0; }
else if (m > 9.5 && m < 10.5) { kind = 2.0; }
else if (m < 0.5) { }
else if (m < 1.5) {                                    // wooden floorboards
  float row = floor(vPos.z * 5.0);
  float px = vPos.x * 0.7 + h.hash(float2(row, 3.0)) * 9.0;
  base *= 0.78 + 0.36 * h.hash(float2(row, floor(px)));
  base *= 0.92 + 0.08 * h.noise(float2(vPos.x * 16.0, vPos.z * 2.0 + row));
  float seam = max(step(0.93, frac(vPos.z * 5.0)), step(0.985, frac(px)));
  base *= 1.0 - 0.45 * seam;
} else if (m < 2.5) {                                  // checker tiles
  float2 t = vPos.xz * 2.0;
  base *= lerp(0.6, 1.0, h.gmod(floor(t.x) + floor(t.y), 2.0));
  float2 g = frac(t);
  base *= 1.0 - 0.25 * max(step(0.96, g.x), step(0.96, g.y));
} else if (m < 3.5) {                                  // inside walls: stripes, rail, skirting
  base *= 0.95 + 0.05 * step(0.5, frac((vPos.x + vPos.z) * 3.0));
  if (vPos.y < 0.16) base *= 0.42;
  else if (vPos.y < 0.95) base *= 0.8;
  else if (vPos.y < 1.02) base *= 0.6;
} else if (m < 4.5) {                                  // grass
  base *= 0.7 + 0.5 * h.noise(vPos.xz * 2.5) * h.noise(vPos.xz * 9.0 + 4.0) + 0.25 * h.hash(floor(vPos.xz * 24.0));
} else if (m < 5.5) {                                  // paving stones
  float row = floor(vPos.z * 2.0);
  float2 t = float2(vPos.x * 2.0 + 0.5 * h.gmod(row, 2.0), vPos.z * 2.0);
  base *= 0.8 + 0.3 * h.hash(floor(t));
  float2 g = frac(t);
  base *= 1.0 - 0.45 * max(step(0.92, g.x), step(0.92, g.y));
} else if (m < 6.5) {                                  // roof shingles
  float row = floor(vPos.y * 4.0);
  float px = vPos.x * 1.6 + 0.5 * h.gmod(row, 2.0);
  base *= 0.82 + 0.25 * h.hash(float2(row, floor(px)));
  base *= 1.0 - 0.3 * max(step(0.88, frac(vPos.y * 4.0)), step(0.94, frac(px)));
} else if (m < 7.5) {                                  // wooden siding
  base *= 1.0 - 0.22 * step(0.88, frac(vPos.y * 4.5));
} else if (m < 8.5) {                                  // castle stone blocks
  float row = floor(vPos.y * 2.5);
  float px = (vPos.x + vPos.z) * 1.4 + 0.5 * h.gmod(row, 2.0);
  base *= 0.8 + 0.28 * h.hash(float2(row, floor(px)));
  base *= 1.0 - 0.4 * max(step(0.9, frac(vPos.y * 2.5)), step(0.94, frac(px)));
} else if (m > 10.5 && m < 11.5) {                     // space station hull panels, with a glowing strip
  if (vPos.y > 2.16 && vPos.y < 2.22) { base = float3(0.37, 0.94, 1.0); kind = 1.0; }
  else {
    float2 t = float2(vPos.x + vPos.z, vPos.y * 1.25 + 0.3);
    float2 g = frac(t);
    base *= 0.9 + 0.1 * h.hash(floor(t));
    base *= 1.0 - 0.3 * max(step(0.965, g.x), step(0.95, g.y));
    float2 q = abs(g - 0.5);
    base *= 1.0 - 0.3 * step(0.39, q.x) * step(0.36, q.y) * step(q.x, 0.43) * step(q.y, 0.41);
    if (vPos.y < 0.14) base *= 0.5;
  }
} else if (m > 11.5 && m < 12.5) {                     // metal deck plates
  float2 g = frac(vPos.xz);
  base *= 0.88 + 0.12 * h.hash(floor(vPos.xz));
  base *= 1.0 - 0.4 * max(step(0.97, g.x), step(0.97, g.y));
  float2 q = frac(vPos.xz * 6.0) - 0.5;
  base *= 1.0 - 0.1 * step(dot(q, q), 0.03);
} else if (m > 12.5 && m < 13.5) {                     // robot factory steel panels, with a yellow and black warning stripe
  float u = vPos.x + vPos.z;
  if (vPos.y > 0.14 && vPos.y < 0.4) {
    base = lerp(float3(0.08, 0.08, 0.09), float3(1.0, 0.78, 0.2), step(0.5, frac((u + vPos.y) * 1.5)));
  } else {
    float2 t = float2(u * 0.75, vPos.y * 0.95 + 0.1);
    float2 g = frac(t);
    base *= 0.88 + 0.12 * h.hash(floor(t));
    base *= 1.0 - 0.35 * max(step(0.97, g.x), step(0.96, g.y));
    float2 q = frac(t * 6.0) - 0.5;
    float edge = max(step(0.4, abs(g.x - 0.5)), step(0.4, abs(g.y - 0.5)));
    base *= 1.0 - 0.3 * edge * step(dot(q, q), 0.04);
  }
}
return float4(saturate(base), kind);
'''

# the light a surface gives off by itself: glow, a little "everything is a bit lit" light, and the fog
EMIS = r'''
float3 lin = pow(max(S.rgb, 0.0), 2.2);
float d = length(Cam - WPos);
float fog = saturate(d / max(FogD, 1.0)); fog *= fog;
float3 e;
if (S.a > 1.5) { e = lin * pow(0.32 + Amb * 0.6 + 0.4 * max(N.z, 0.0), 2.2); fog = 0.0; }
else if (S.a > 0.5) { e = lin * Glow; fog = 0.0; }
else e = lin * pow(Amb, 2.2) * AmbBoost * (0.8 + 0.2 * N.z);
return lerp(e, FogC, fog);
'''

BASE = r'''
float3 lin = pow(max(S.rgb, 0.0), 2.2);
float d = length(Cam - WPos);
float fog = saturate(d / max(FogD, 1.0)); fog *= fog;
return lin * (S.a > 0.5 ? 0.0 : 1.0) * (1.0 - fog);
'''

# the web game turns every surface to face you before lighting it; do the same here
FACE = r'''
float3 n = normalize(N);
return dot(n, V) < 0.0 ? -n : n;
'''

FX = r'''
return pow(max(Col, 0.0), 2.2);
'''


def fresh_material(name):
    path = FOLDER + '/' + name
    if eal.does_asset_exist(path):
        mat = eal.load_asset(path)
        mel.delete_all_material_expressions(mat)
    else:
        mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, FOLDER, unreal.Material, unreal.MaterialFactoryNew())
    return mat


def node(mat, cls, x, y, **props):
    e = mel.create_material_expression(mat, cls, x, y)
    for k, v in props.items():
        e.set_editor_property(k, v)
    return e


def custom(mat, x, y, code, out_type, inputs, description):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionCustom, x, y)
    e.set_editor_property('description', description)
    e.set_editor_property('output_type', out_type)
    ins = []
    for name in inputs:
        ci = unreal.CustomInput()
        ci.set_editor_property('input_name', name)
        ins.append(ci)
    e.set_editor_property('inputs', ins)
    e.set_editor_property('code', code)
    return e


def link(a, b, pin, out=''):
    if not mel.connect_material_expressions(a, out, b, pin):
        unreal.log_error('could not connect %s -> %s.%s' % (a.get_name(), b.get_name(), pin))


def make_main():
    mat = fresh_material('M_Heist')
    mat.set_editor_property('two_sided', True)
    mat.set_editor_property('tangent_space_normal', False)
    col = node(mat, unreal.MaterialExpressionVertexColor, -1300, -200)
    uv = node(mat, unreal.MaterialExpressionTextureCoordinate, -1300, 0)
    wpos = node(mat, unreal.MaterialExpressionWorldPosition, -1300, 150)
    nrm = node(mat, unreal.MaterialExpressionVertexNormalWS, -1300, 300)
    cam = node(mat, unreal.MaterialExpressionCameraPositionWS, -1300, 450)
    amb = node(mat, unreal.MaterialExpressionScalarParameter, -1300, 600, parameter_name='Ambient', default_value=0.3)
    boost = node(mat, unreal.MaterialExpressionScalarParameter, -1300, 700, parameter_name='AmbBoost', default_value=2.4)
    glow = node(mat, unreal.MaterialExpressionScalarParameter, -1300, 800, parameter_name='Glow', default_value=2.6)
    fogd = node(mat, unreal.MaterialExpressionScalarParameter, -1300, 900, parameter_name='FogDist', default_value=3000.0)
    fogc = node(mat, unreal.MaterialExpressionVectorParameter, -1300, 1000, parameter_name='FogColor', default_value=unreal.LinearColor(0, 0, 0, 1))

    shade = custom(mat, -900, 0, SHADE, unreal.CustomMaterialOutputType.CMOT_FLOAT4, ['Col', 'UV', 'WPos'], 'NightHeistShade')
    link(col, shade, 'Col'); link(uv, shade, 'UV'); link(wpos, shade, 'WPos')

    emis = custom(mat, -450, 300, EMIS, unreal.CustomMaterialOutputType.CMOT_FLOAT3, ['S', 'N', 'Amb', 'AmbBoost', 'Glow', 'FogC', 'FogD', 'WPos', 'Cam'], 'NightHeistGlow')
    link(shade, emis, 'S'); link(nrm, emis, 'N'); link(amb, emis, 'Amb'); link(boost, emis, 'AmbBoost'); link(glow, emis, 'Glow')
    link(fogc, emis, 'FogC'); link(fogd, emis, 'FogD'); link(wpos, emis, 'WPos'); link(cam, emis, 'Cam')

    base = custom(mat, -450, 0, BASE, unreal.CustomMaterialOutputType.CMOT_FLOAT3, ['S', 'FogD', 'WPos', 'Cam'], 'NightHeistColour')
    link(shade, base, 'S'); link(fogd, base, 'FogD'); link(wpos, base, 'WPos'); link(cam, base, 'Cam')

    view = node(mat, unreal.MaterialExpressionCameraVectorWS, -1300, 1150)
    face = custom(mat, -900, 1100, FACE, unreal.CustomMaterialOutputType.CMOT_FLOAT3, ['N', 'V'], 'NightHeistFaceYou')
    link(nrm, face, 'N'); link(view, face, 'V')
    link(face, emis, 'N')
    mel.connect_material_property(face, '', unreal.MaterialProperty.MP_NORMAL)
    rough = node(mat, unreal.MaterialExpressionConstant, -450, 600, r=0.82)
    spec = node(mat, unreal.MaterialExpressionConstant, -450, 700, r=0.22)
    mel.connect_material_property(base, '', unreal.MaterialProperty.MP_BASE_COLOR)
    mel.connect_material_property(emis, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    mel.connect_material_property(rough, '', unreal.MaterialProperty.MP_ROUGHNESS)
    mel.connect_material_property(spec, '', unreal.MaterialProperty.MP_SPECULAR)
    mel.recompile_material(mat)
    eal.save_loaded_asset(mat)
    unreal.log('made ' + mat.get_path_name())


def make_fx():
    mat = fresh_material('M_HeistFx')
    mat.set_editor_property('two_sided', True)
    mat.set_editor_property('blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
    col = node(mat, unreal.MaterialExpressionVertexColor, -900, 0)
    op = node(mat, unreal.MaterialExpressionScalarParameter, -900, 250, parameter_name='Opacity', default_value=0.17)
    fx = custom(mat, -500, 0, FX, unreal.CustomMaterialOutputType.CMOT_FLOAT3, ['Col'], 'NightHeistCone')
    link(col, fx, 'Col')
    mel.connect_material_property(fx, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    mel.connect_material_property(op, '', unreal.MaterialProperty.MP_OPACITY)
    mel.recompile_material(mat)
    eal.save_loaded_asset(mat)
    unreal.log('made ' + mat.get_path_name())


make_main()
make_fx()
unreal.log('Night Heist materials are ready.')
