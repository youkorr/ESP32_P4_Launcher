import os, sys
HERE=os.path.dirname(os.path.abspath(__file__))
ROOT=os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0,os.path.join(ROOT,"papp-sdk","tools"))
import papp_build
COMMON=os.path.join(ROOT,"apps","education","common")
papp_build.build("workspace_netbench",[os.path.join(HERE,"main.c"),os.path.join(COMMON,"edu_ui.c")],libc=True,includes=[COMMON])
