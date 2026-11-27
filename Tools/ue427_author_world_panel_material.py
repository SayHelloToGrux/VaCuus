# UE 4.27 port: authors /VaCuus/UE4/M_VaCuusWorldPanel, the 4.27 twin of the world-panel preset.
#
# Same graph as docs/research/proofs/m5-t6-worldspace/author_world_panel_material.py (the UE5
# preset /VaCuus/M_VaCuusWorldPanel); that asset is saved by UE5 and UE 4.27 cannot load it, so
# 4.27 references this one instead (VaCuusWorldComponent.cpp). UE5 can load a 4.27 asset, but its
# component keeps pointing at the upstream preset.
#
# Run with UE 4.27 (no editor open on the project):
#   UE4Editor-Cmd.exe <Project>.uproject -run=pythonscript -script="<this file>" -nohmd -unattended
#
#   sample  = TextureSampleParameter2D "VaCuusUI" (linear color: the RT is non-sRGB and holds
#             display-encoded, premultiplied pixels)
#   decoded = lerp(sample.rgb, pow(sample.rgb, 2.2), "VaCuusDecodeSRGB")
#   face    = max(saturate(TwoSidedSign), "VaCuusBackfaceOpacity")
#   exposure = lerp(1, 1 / EyeAdaptation, "VaCuusIgnoreExposure")  -- 4.27 port addition, default 1: the
#             panel cancels scene exposure (auto or fixed), so UI brightness does not follow the scene.
#             The tonemapper curve still applies (a world material cannot skip it).
#   Emissive = decoded * face * exposure, Opacity = sample.a * face, blend AlphaComposite, unlit, two-sided.
import unreal

ASSET_PATH = "/VaCuus/UE4"
ASSET_NAME = "M_VaCuusWorldPanel"
FULL_PATH = ASSET_PATH + "/" + ASSET_NAME
DECODE_SRGB_DEFAULT = 1.0

lib = unreal.MaterialEditingLibrary
asset_tools = unreal.AssetToolsHelpers.get_asset_tools()

if unreal.EditorAssetLibrary.does_asset_exist(FULL_PATH):
    unreal.EditorAssetLibrary.delete_asset(FULL_PATH)

mat = asset_tools.create_asset(ASSET_NAME, ASSET_PATH, unreal.Material, unreal.MaterialFactoryNew())
assert mat is not None, "create_asset failed"

mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ALPHA_COMPOSITE)
mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
mat.set_editor_property("two_sided", True)
mat.set_editor_property("enable_responsive_aa", True)

ts = lib.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -900, 0)
ts.set_editor_property("parameter_name", "VaCuusUI")
ts.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
white = unreal.EditorAssetLibrary.load_asset("/Engine/EngineResources/WhiteSquareTexture")
if white:
    ts.set_editor_property("texture", white)

power = lib.create_material_expression(mat, unreal.MaterialExpressionPower, -600, -100)
power.set_editor_property("const_exponent", 2.2)
lib.connect_material_expressions(ts, "RGB", power, "Base")

decode = lib.create_material_expression(mat, unreal.MaterialExpressionScalarParameter, -600, -250)
decode.set_editor_property("parameter_name", "VaCuusDecodeSRGB")
decode.set_editor_property("default_value", DECODE_SRGB_DEFAULT)

lerp = lib.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, -400, -100)
lib.connect_material_expressions(ts, "RGB", lerp, "A")
lib.connect_material_expressions(power, "", lerp, "B")
lib.connect_material_expressions(decode, "", lerp, "Alpha")

two_sided_sign = lib.create_material_expression(mat, unreal.MaterialExpressionTwoSidedSign, -600, 250)
saturate = lib.create_material_expression(mat, unreal.MaterialExpressionSaturate, -450, 250)
lib.connect_material_expressions(two_sided_sign, "", saturate, "")
backface = lib.create_material_expression(mat, unreal.MaterialExpressionScalarParameter, -450, 380)
backface.set_editor_property("parameter_name", "VaCuusBackfaceOpacity")
backface.set_editor_property("default_value", 1.0)
face = lib.create_material_expression(mat, unreal.MaterialExpressionMax, -300, 300)
lib.connect_material_expressions(saturate, "", face, "A")
lib.connect_material_expressions(backface, "", face, "B")

eye = lib.create_material_expression(mat, unreal.MaterialExpressionEyeAdaptation, -600, -420)
inv_eye = lib.create_material_expression(mat, unreal.MaterialExpressionDivide, -450, -420)
inv_eye.set_editor_property("const_a", 1.0)
lib.connect_material_expressions(eye, "", inv_eye, "B")
ignore = lib.create_material_expression(mat, unreal.MaterialExpressionScalarParameter, -450, -520)
ignore.set_editor_property("parameter_name", "VaCuusIgnoreExposure")
ignore.set_editor_property("default_value", 1.0)
exposure = lib.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, -300, -420)
exposure.set_editor_property("const_a", 1.0)
lib.connect_material_expressions(inv_eye, "", exposure, "B")
lib.connect_material_expressions(ignore, "", exposure, "Alpha")
decoded_exposed = lib.create_material_expression(mat, unreal.MaterialExpressionMultiply, -250, -150)
lib.connect_material_expressions(lerp, "", decoded_exposed, "A")
lib.connect_material_expressions(exposure, "", decoded_exposed, "B")
emissive = lib.create_material_expression(mat, unreal.MaterialExpressionMultiply, -150, -50)
lib.connect_material_expressions(decoded_exposed, "", emissive, "A")
lib.connect_material_expressions(face, "", emissive, "B")
opacity = lib.create_material_expression(mat, unreal.MaterialExpressionMultiply, -150, 150)
lib.connect_material_expressions(ts, "A", opacity, "A")
lib.connect_material_expressions(face, "", opacity, "B")

lib.connect_material_property(emissive, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
lib.connect_material_property(opacity, "", unreal.MaterialProperty.MP_OPACITY)

lib.recompile_material(mat)
ok = unreal.EditorAssetLibrary.save_asset(FULL_PATH, only_if_is_dirty=False)
unreal.log("VACUUS_UE427_MATERIAL saved={} path={}".format(ok, FULL_PATH))
assert ok, "save_asset failed"
