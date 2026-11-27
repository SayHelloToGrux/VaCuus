"""Create the legacy DevUIBundle marker with the UE 4.27 editor Python commandlet."""

import unreal

if not unreal.SystemLibrary.get_engine_version().startswith("4.27."):
    raise RuntimeError("Use UE 4.27 to create this package")

directory = "/VaCuus/UE4/Bundles"
name = "DevUIBundle"
package_path = directory + "/" + name
assets = unreal.EditorAssetLibrary
unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous(["/VaCuus/UE4"], True)
if not assets.does_asset_exist(package_path):
    bundle_class = unreal.load_class(None, "/Script/VaCuus.VaCuusBundle")
    factory_class = unreal.load_class(None, "/Script/VaCuusEditor.VaCuusBundleFactory")
    if bundle_class is None or factory_class is None:
        raise RuntimeError("The VaCuus bundle and factory classes must be loaded")
    factory = unreal.new_object(factory_class)
    asset = unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, directory, bundle_class, factory)
    if asset is None or not assets.save_loaded_asset(asset):
        raise RuntimeError("Could not save " + package_path)
unreal.log("VaCuus 4.27 demo bundle: " + package_path)
