"""Author the VaCuus 4.27 UI material fixtures in /VaCuus/UE4.

Run in UE 4.27 with PythonScriptPlugin and EditorScriptingUtilities enabled.
Use the editor's pythonscript commandlet with -script pointing at this file.
"""

import os
import runpy
from pathlib import Path

import unreal

if not unreal.SystemLibrary.get_engine_version().startswith("4.27."):
    raise RuntimeError("Use UE 4.27 to create these packages")

tools = Path(__file__).resolve().parent
unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous(["/VaCuus/UE4"], True)
spike_script = tools.parent / "docs/research/proofs/m5-t5-material-spike/author_spike_materials.py"
os.environ["VACUUS_SPIKE_ROOT"] = "/VaCuus/UE4/Spike"
runpy.run_path(str(spike_script), run_name="__main__")
os.environ["VACUUS_MATERIAL_BOX_UE427"] = "1"
os.environ.pop("VACUUS_MATERIAL_BOX_PROBE", None)
runpy.run_path(str(tools / "author_material_box_demo.py"), run_name="__main__")
