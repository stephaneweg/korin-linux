# linux-ports/Makefile -- Koton, Arabesque, Budget mensuel, TerraCube et Forge pour Linux (Fedora) : l'interface sur
# GTK 4, le son sur FluidSynth, le reseau sur OpenSSL, le coffre a secrets sur libsecret, la 3D de TerraCube sur
# OpenGL ES 3 (EGL), la CAO de Forge sur OpenCASCADE et PlaneGCS.
# Les sources des apps restent dans src/apps/<app> (compilees telles quelles) ; ici, les couches qui remplacent les
# kits de Korin (common/) et l'entree de chaque programme (<app>/linux_main.cpp).
#
#   make            -> bin/arabesque, bin/koton, bin/koton-plugins/<id>/, bin/llm, bin/budget, bin/terracube, bin/forge
#   make clean
#
# Dependances (Fedora) : gcc-c++ make pkgconf gtk4-devel fluidsynth-devel openssl-devel libsecret-devel python3
# fluid-soundfont-gm (sans libsecret-devel, Budget se construit sans coffre a secrets : banque.json et le .pem) ;
# TerraCube : libglvnd-devel (EGL, GLES 3), wayland-devel, zlib-devel ; Forge : opencascade-devel eigen3-devel boost-devel

ROOT  := ..
SRC   := $(ROOT)/src
B     := build
GEN   := $(B)/gen
PKGS  := gtk4 fluidsynth gdk-pixbuf-2.0 wayland-client
# (Korin Linux : libkorin-theme, les fenetres des apps au theme du bureau ; ailleurs, le style de GTK)
KTH   := $(shell pkg-config --exists korin-theme && echo 1)
ifeq ($(KTH),1)
PKGS  += korin-theme
KTHCF := -DKPORT_KORIN_THEME
endif
PKGCF := $(shell pkg-config --cflags $(PKGS)) $(KTHCF)
PKGLB := $(shell pkg-config --libs $(PKGS))

CXX      ?= g++
OPT      ?= -O2
WARN     := -Wall -Wno-unused-function -Wno-unused-variable -Wno-unused-but-set-variable -Wno-write-strings -Wno-comment -Wno-reorder -Wno-format-truncation -Wno-deprecated-declarations
COMMON   := $(OPT) -g0 -pthread -Icommon -Icommon/include -I$(SRC)/kits/uikit/include -I$(GEN)
# (les apps de Korin : sans exceptions ni RTTI, comme tools/webkit/build-koton.sh et tools/office/build.sh)
APPF     := -std=gnu++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics $(WARN) -Wno-sign-compare -Wno-class-memaccess \
	-Wno-format-truncation -Wno-stringop-truncation -Wno-misleading-indentation -Wno-unused-result
SHIMF    := -std=gnu++17 $(WARN) $(PKGCF)
WRAP     := -Wl,--wrap=open,--wrap=fopen,--wrap=opendir,--wrap=readdir,--wrap=closedir,--wrap=mkdir,--wrap=stat,--wrap=access,--wrap=unlink,--wrap=remove,--wrap=rename,--wrap=posix_spawn,--wrap=pthread_create
LIBS     := $(PKGLB) -lpthread -ldl -lm

# (la souris prise de TerraCube sous Wayland : deux protocoles, common/wayland/*.xml, compiles par wayland-scanner)
WL_PROTO := relative-pointer-unstable-v1 pointer-constraints-unstable-v1
WL_HDR   := $(patsubst %,$(GEN)/%.h,$(WL_PROTO))
WL_OBJ   := $(patsubst %,$(B)/common/%.o,$(WL_PROTO))
UI_OBJ   := $(B)/common/uikit_gtk.o $(WL_OBJ)
SHIM_OBJ := $(UI_OBJ) $(B)/common/audiokit_fluid.o $(B)/common/korin_paths.o $(B)/common/korin_thread.o $(B)/common/korin_sys.o

# ---- Arabesque (src/apps/arabesque) : le moteur se compile sans FMA, memes bits partout (tools/office/build.sh) ----
AR      := $(SRC)/apps/arabesque
AR_F    := $(COMMON) $(APPF) -ffp-contract=off -I$(AR)
AR_OBJ  := $(B)/arabesque/main.o $(B)/arabesque/linux_main.o

# ---- Koton (src/apps/koton) ----
KT      := $(SRC)/apps/koton
KT_F    := $(COMMON) $(APPF) -I$(KT) -I$(KT)/ui
KT_SRC  := $(wildcard $(KT)/engine/*.cpp) $(wildcard $(KT)/ui/*.cpp) $(KT)/plug/plughost.cpp $(KT)/plug/plugctx.cpp
KT_OBJ  := $(patsubst $(KT)/%.cpp,$(B)/koton/%.o,$(KT_SRC)) $(B)/koton/main.o $(B)/koton/linux_main.o
KT_HDR  := $(wildcard $(KT)/*.h $(KT)/ui/*.h $(KT)/ui/*.hpp $(KT)/engine/*.h $(KT)/plug/*.h)
PLUGINS := $(notdir $(wildcard $(KT)/plugins/*))
PLUG_BIN := $(foreach p,$(PLUGINS),bin/koton-plugins/$(p)/main bin/koton-plugins/$(p)/plugin.json)

# ---- Budget mensuel (src/apps/budget) : UIKit sans le son, OpenSSL (la banque), libsecret (le coffre) s'il est la ----
BG      := $(SRC)/apps/budget
SSLCF   := $(shell pkg-config --cflags openssl)
SSLLB   := $(shell pkg-config --libs openssl)
SECRET  := $(shell pkg-config --exists libsecret-1 && echo 1)
ifeq ($(SECRET),1)
SECRETCF := $(shell pkg-config --cflags libsecret-1) -DKPORT_LIBSECRET
SECRETLB := $(shell pkg-config --libs libsecret-1)
endif
BG_F    := $(COMMON) $(APPF) -I$(BG) $(SSLCF)
BG_OBJ  := $(B)/budget/main.o $(B)/budget/linux_main.o $(UI_OBJ) $(B)/common/korin_paths.o \
	$(B)/common/korin_thread.o $(B)/common/korin_sys.o $(B)/common/korin_vault.o
BG_LIBS := $(shell pkg-config --libs gtk4 gdk-pixbuf-2.0 wayland-client) $(SSLLB) $(SECRETLB) -lpthread -ldl -lm

# ---- TerraCube (src/apps/terracube) : OpenGL ES 3 par EGL (common/glkit_egl.cpp), le son par AudioKit (FluidSynth
# pour la sortie), le MCP (json.c de src/lib/acp), le coffre (le jeton du MCP) ; C++ avec exceptions, comme sous Korin
# (tools/pc/apps.sh)
TC      := $(SRC)/apps/terracube
TC_F    := $(OPT) -g0 -pthread -std=gnu++20 $(WARN) -Wno-sign-compare -Wno-unused-result -Wno-class-memaccess -Wno-format-overflow \
	-Icommon -Icommon/include -I$(SRC)/kits/uikit/include -I$(GEN) -I$(ROOT)/tools/mesa/armgl -I$(SRC)/lib/acp -I$(TC)
TC_SRC  := $(wildcard $(TC)/*.cpp)
TC_OBJ  := $(patsubst $(TC)/%.cpp,$(B)/terracube/%.o,$(TC_SRC)) $(B)/terracube/linux_main.o $(B)/acp/json.o
TC_HDR  := $(wildcard $(TC)/*.h) $(ROOT)/tools/mesa/armgl/armgl.h $(ROOT)/tools/mesa/armgl/glview.h
GLLB    := $(shell pkg-config --libs egl glesv2 wayland-egl)
ZLB     := $(shell pkg-config --libs zlib)
KITS_OBJ := $(B)/common/glkit_egl.o $(B)/common/kits_misc.o

# ---- Forge (src/apps/forge) : OpenCASCADE du systeme (opencascade-devel : 7.9 sur Fedora 45, 8.0.1 sous Korin), PlaneGCS
# construit ici (forge/build-planegcs.sh : les sources de FreeCAD de tools/cao/env.sh, l'Eigen du systeme) ; la vue rendue
# par le processeur dans une surface d'UIKit ; le MCP (json.c de src/lib/acp), le coffre (le jeton du MCP)
FG      := $(SRC)/apps/forge
OCCI    := /usr/include/opencascade
PGCS    := $(B)/cao/host/planegcs
FG_F    := $(OPT) -g0 -pthread -std=gnu++20 $(WARN) -Wno-sign-compare -Wno-unused-result -Wno-class-memaccess -Wno-format-overflow \
	-Wno-dangling-reference -Wno-overloaded-virtual -Icommon -Icommon/include -I$(SRC)/kits/uikit/include -I$(GEN) -I$(SRC)/lib/acp \
	-I$(FG) -isystem $(OCCI) -I$(PGCS)/include -isystem /usr/include/eigen3
FG_SRC  := $(wildcard $(FG)/*.cpp)
FG_OBJ  := $(patsubst $(FG)/%.cpp,$(B)/forge/%.o,$(FG_SRC)) $(B)/forge/linux_main.o $(B)/forge/occt_paths.o $(B)/acp/json.o
FG_HDR  := $(wildcard $(FG)/*.h $(FG)/*.inc)
# (les toolkits d'OCCT de tools/pc/apps.sh, ceux de Fedora en .so)
OCCT_TK := TKDESTEP TKDEIGES TKDESTL TKXCAF TKVCAF TKV3d TKService TKCAF TKLCAF TKCDF TKDE TKXSBase TKFillet TKOffset TKFeat \
	TKBool TKBO TKPrim TKHLR TKMesh TKShHealing TKTopAlgo TKGeomAlgo TKBRep TKGeomBase TKG3d TKG2d TKMath TKernel
FG_LIBS := $(addprefix -l,$(OCCT_TK)) $(PGCS)/lib/libplanegcs.a

all: bin/arabesque bin/koton $(PLUG_BIN) bin/llm bin/budget bin/terracube bin/forge

# les interfaces C des kits, generees de leurs .abi (comme sur Korin : tools/kits/abi2c.py)
$(GEN)/uikit_abi.h: $(SRC)/kits/uikit/uikit.abi $(ROOT)/tools/kits/abi2c.py
	@mkdir -p $(GEN)
	python3 -I $(ROOT)/tools/kits/abi2c.py $< $(GEN) --arch x86_64 \
		--const $(SRC)/inc/armpi.inc $(SRC)/inc/ws_ext.inc $(SRC)/kits/uikit/uikit.inc
	@# (les drapeaux d'ouverture de Korin portent les noms POSIX avec d'autres valeurs : inclus avant <fcntl.h>, ils
	@#  remplaceraient ceux de Linux -- O_NONBLOCK 32 laisse le tube de llm bloquant, O_TRUNC 8 ne tronque pas)
	sed -i -E '/^#ifndef (O_TRUNC|O_APPEND|O_NONBLOCK)$$/,/^#endif$$/d' $@
$(GEN)/audiokit_abi.h: $(SRC)/kits/audiokit/audiokit.abi $(ROOT)/tools/kits/abi2c.py
	@mkdir -p $(GEN)
	python3 -I $(ROOT)/tools/kits/abi2c.py $< $(GEN) --arch x86_64 --const $(SRC)/kits/audiokit/audiokit.inc
$(GEN)/netkit_abi.h: $(SRC)/kits/netkit/netkit.abi $(ROOT)/tools/kits/abi2c.py
	@mkdir -p $(GEN)
	python3 -I $(ROOT)/tools/kits/abi2c.py $< $(GEN) --arch x86_64 --const $(SRC)/kits/netkit/netkit.inc
$(GEN)/archivekit_abi.h: $(SRC)/kits/archivekit/archivekit.abi $(ROOT)/tools/kits/abi2c.py
	@mkdir -p $(GEN)
	python3 -I $(ROOT)/tools/kits/abi2c.py $< $(GEN) --arch x86_64 --const $(SRC)/kits/archivekit/archivekit.inc
$(GEN)/%.h: common/wayland/%.xml
	@mkdir -p $(GEN)
	wayland-scanner client-header $< $@
$(GEN)/%.c: common/wayland/%.xml
	@mkdir -p $(GEN)
	wayland-scanner private-code $< $@
$(B)/common/%.o: $(GEN)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(OPT) -fPIC $(shell pkg-config --cflags wayland-client) -c $< -o $@
HDRS := $(GEN)/uikit_abi.h $(GEN)/audiokit_abi.h $(GEN)/netkit_abi.h $(GEN)/archivekit_abi.h $(WL_HDR) common/korin_port.h common/include/armpi/syscall.h

$(B)/common/%.o: common/%.cpp $(HDRS)
	@mkdir -p $(dir $@)
	$(CXX) $(COMMON) $(SHIMF) -c $< -o $@
$(B)/common/glkit_egl.o: common/glkit_egl.cpp $(HDRS) $(ROOT)/tools/mesa/armgl/armgl.h
	@mkdir -p $(dir $@)
	$(CXX) $(COMMON) $(SHIMF) -I$(ROOT)/tools/mesa/armgl -c $< -o $@

# (le coffre : avec libsecret si libsecret-devel est la ; le .o se refait quand ce choix change)
$(B)/common/korin_vault.o: common/korin_vault.cpp $(HDRS) $(B)/common/.secret-$(or $(SECRET),0)
	@mkdir -p $(dir $@)
	$(CXX) $(COMMON) $(SHIMF) $(SECRETCF) -c $< -o $@
$(B)/common/.secret-%:
	@mkdir -p $(dir $@)
	@rm -f $(B)/common/.secret-*
	@touch $@

$(B)/arabesque/main.o: $(AR)/main.cpp $(wildcard $(AR)/*.h) $(HDRS)
	@mkdir -p $(dir $@)
	$(CXX) $(AR_F) -Dmain=kport_app_main -c $< -o $@
$(B)/arabesque/linux_main.o: arabesque/linux_main.cpp $(wildcard $(AR)/*.h) $(HDRS)
	@mkdir -p $(dir $@)
	$(CXX) $(AR_F) -c $< -o $@
bin/arabesque: $(AR_OBJ) $(SHIM_OBJ)
	@mkdir -p bin
	$(CXX) $(OPT) -pthread $^ $(WRAP) $(LIBS) -o $@
	strip $@

$(B)/koton/main.o: $(KT)/main.cpp $(KT_HDR) $(HDRS)
	@mkdir -p $(dir $@)
	$(CXX) $(KT_F) -Dmain=kport_app_main -c $< -o $@
$(B)/koton/linux_main.o: koton/linux_main.cpp $(KT_HDR) $(HDRS)
	@mkdir -p $(dir $@)
	$(CXX) $(KT_F) -c $< -o $@
$(B)/koton/%.o: $(KT)/%.cpp $(KT_HDR) $(HDRS)
	@mkdir -p $(dir $@)
	$(CXX) $(KT_F) -c $< -o $@
bin/koton: $(KT_OBJ) $(SHIM_OBJ)
	@mkdir -p bin
	$(CXX) $(OPT) -pthread $^ $(WRAP) $(LIBS) -o $@
	strip $@

$(B)/budget/main.o: $(BG)/main.cpp $(wildcard $(BG)/*.h) $(SRC)/apps/pocketqi/http.h $(SRC)/lib/keyvault/keyvault.h $(HDRS)
	@mkdir -p $(dir $@)
	$(CXX) $(BG_F) -Dmain=kport_app_main -c $< -o $@
$(B)/budget/linux_main.o: budget/linux_main.cpp $(SRC)/lib/keyvault/keyvault.h $(HDRS)
	@mkdir -p $(dir $@)
	$(CXX) $(BG_F) -c $< -o $@
bin/budget: $(BG_OBJ)
	@mkdir -p bin
	$(CXX) $(OPT) -pthread $^ $(WRAP) $(BG_LIBS) -o $@
	strip $@

# les greffons de Koton : un programme chacun, POSIX seul (plug/kplug.h), dans bin/koton-plugins/<id>/ (le dossier
# /apps/koton.app/plugins de Korin : korin_paths.cpp)
bin/koton-plugins/%/main: $(KT)/plugins/%/main.cpp $(KT_HDR) $(B)/common/korin_thread.o
	@mkdir -p $(dir $@)
	$(CXX) $(OPT) -g0 -pthread -std=gnu++17 -fno-exceptions -fno-rtti $(WARN) -Wno-sign-compare -I$(KT) -I$(KT)/ui -I$(KT)/plug $< \
		$(B)/common/korin_thread.o -Wl,--wrap=pthread_create -lm -o $@
	strip $@
bin/koton-plugins/%/plugin.json: $(KT)/plugins/%/plugin.json
	@mkdir -p $(dir $@)
	cp $< $@

# llm (src/bin/llm) : l'aide reseau de « Composer avec l'IA » de Koton, sur OpenSSL (/bin/llm de Korin -> bin/llm)
bin/llm: $(SRC)/bin/llm/main.cpp
	@mkdir -p bin
	$(CXX) $(OPT) -g0 -std=gnu++17 -fno-exceptions -fno-rtti $(WARN) -I$(KT)/ui $< $(shell pkg-config --cflags --libs openssl) -o $@
	strip $@

# ---- TerraCube ----
$(B)/terracube/main.o: $(TC)/main.cpp $(TC_HDR) $(HDRS)
	@mkdir -p $(dir $@)
	$(CXX) $(TC_F) -Dmain=kport_app_main -c $< -o $@
$(B)/terracube/linux_main.o: terracube/linux_main.cpp $(HDRS)
	@mkdir -p $(dir $@)
	$(CXX) $(TC_F) -c $< -o $@
$(B)/terracube/%.o: $(TC)/%.cpp $(TC_HDR) $(HDRS)
	@mkdir -p $(dir $@)
	$(CXX) $(TC_F) -c $< -o $@
$(B)/acp/json.o: $(SRC)/lib/acp/json.c $(SRC)/lib/acp/json.h
	@mkdir -p $(dir $@)
	$(CC) $(OPT) -g0 -c $< -o $@
bin/terracube: $(TC_OBJ) $(SHIM_OBJ) $(KITS_OBJ) $(B)/common/korin_vault.o
	@mkdir -p bin
	$(CXX) $(OPT) -pthread $^ $(WRAP) $(LIBS) $(SECRETLB) $(GLLB) $(ZLB) -o $@
	strip $@

# ---- Forge ----
$(PGCS)/lib/libplanegcs.a: forge/build-planegcs.sh $(ROOT)/tools/cao/build-planegcs.sh $(ROOT)/tools/cao/env.sh
	sh forge/build-planegcs.sh
$(B)/forge/main.o: $(FG)/main.cpp $(FG_HDR) $(HDRS) $(PGCS)/lib/libplanegcs.a
	@mkdir -p $(dir $@)
	$(CXX) $(FG_F) -Dmain=kport_app_main -c $< -o $@
$(B)/forge/linux_main.o: forge/linux_main.cpp $(HDRS)
	@mkdir -p $(dir $@)
	$(CXX) $(FG_F) -c $< -o $@
$(B)/forge/occt_paths.o: forge/occt_paths.cpp common/korin_port.h
	@mkdir -p $(dir $@)
	$(CXX) $(OPT) -g0 -Icommon -c $< -o $@
$(B)/forge/%.o: $(FG)/%.cpp $(FG_HDR) $(HDRS) $(PGCS)/lib/libplanegcs.a
	@mkdir -p $(dir $@)
	$(CXX) $(FG_F) -c $< -o $@
bin/forge: $(FG_OBJ) $(UI_OBJ) $(B)/common/korin_paths.o $(B)/common/korin_thread.o $(B)/common/korin_sys.o $(B)/common/kits_misc.o $(B)/common/korin_vault.o $(PGCS)/lib/libplanegcs.a
	@mkdir -p bin
	$(CXX) $(OPT) -pthread $(filter %.o,$^) $(WRAP) -Wl,--export-dynamic-symbol=fopen,--export-dynamic-symbol=fopen64,--export-dynamic-symbol=open,--export-dynamic-symbol=open64 $(FG_LIBS) $(shell pkg-config --libs gtk4 gdk-pixbuf-2.0 wayland-client) $(SECRETLB) $(ZLB) -lpthread -ldl -lm -o $@
	strip $@

# ---- Les emulateurs (src/apps/<emu> : main.cpp et le coeur C++ de chacun, compiles tels quels) sur EmuKit :
# bin/libkorin-emukit.so, le vrai kit (src/kits/emukit/emukit.c, -DKPORT_EMUKIT) sur UIKit et AudioKit des ports
# (common/emukit_kport.cpp : appels systeme, AppKit, manettes). Les manettes par libkorin-gamepad si elle est la (Korin
# Linux : les reglages de Reglages > Manette, le clavier en manette 0 par korin-padkeys), sinon le clavier seul.
#   make emus   -> bin/libkorin-emukit.so, bin/nesemu, bin/gbemu, bin/snesemu, bin/gbaemu, bin/ndsemu, bin/gamelib
EK      := $(SRC)/kits/emukit
EMUS    := nesemu gbemu snesemu gbaemu ndsemu
KGP     := $(shell pkg-config --exists korin-gamepad && echo 1)
ifeq ($(KGP),1)
KGPCF   := $(shell pkg-config --cflags korin-gamepad) -DKPORT_KORIN_GAMEPAD
KGPLB   := $(shell pkg-config --libs korin-gamepad)
# (les emulateurs, lies a libkorin-emukit, trouvent ainsi libkorin-gamepad hors des dossiers habituels)
KGPRL   := -Wl,-rpath-link,$(shell pkg-config --variable=libdir korin-gamepad)
endif
EK_PIC  := $(patsubst %,$(B)/pic/common/%.o,uikit_gtk audiokit_fluid korin_paths korin_thread korin_sys emukit_kport kport_pads glkit_egl $(WL_PROTO)) \
	$(B)/pic/emukit.o $(B)/pic/gpukit.o $(B)/pic/gkgl.o
# (les coeurs : comme tools/emu/build.sh, -O3 sans erreurs de calcul a guetter)
EMU_F   := $(COMMON) $(APPF) -O3 -fno-math-errno -fno-trapping-math -I$(EK)/include

emus: bin/libkorin-emukit.so $(addprefix bin/,$(EMUS)) bin/n3dsemu bin/gcemu bin/n64emu bin/gamelib

$(GEN)/emukit_abi.h: $(EK)/emukit.abi $(ROOT)/tools/kits/abi2c.py
	@mkdir -p $(GEN)
	python3 -I $(ROOT)/tools/kits/abi2c.py $< $(GEN) --arch x86_64 --const $(SRC)/inc/pad.inc $(EK)/emukit.inc
$(B)/pic/common/%.o: common/%.cpp $(HDRS) common/emukit_kport.h $(B)/common/.kgp-$(or $(KGP),0)
	@mkdir -p $(dir $@)
	$(CXX) $(COMMON) $(SHIMF) $(KGPCF) -fPIC -c $< -o $@
$(B)/pic/common/%.o: $(GEN)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(OPT) -fPIC $(shell pkg-config --cflags wayland-client) -c $< -o $@
# (GlKit sur l'EGL du systeme : 3DS, GameCube, N64 rendent par le GPU, Mesa sur le Pi : V3D)
$(B)/pic/common/glkit_egl.o: common/glkit_egl.cpp $(HDRS) $(ROOT)/tools/mesa/armgl/armgl.h
	@mkdir -p $(dir $@)
	$(CXX) $(COMMON) $(SHIMF) -I$(ROOT)/tools/mesa/armgl -fPIC -c $< -o $@
# (GpuKit : la version C du PC, src/kits/gpukit/gpukit.c, et son rendu par GlKit, gl/gkgl.c : le N64)
GK      := $(SRC)/kits/gpukit
$(GEN)/gpukit_abi.h: $(GK)/gpukit.abi $(ROOT)/tools/kits/abi2c.py
	@mkdir -p $(GEN)
	python3 -I $(ROOT)/tools/kits/abi2c.py $< $(GEN) --arch x86_64 --const $(GK)/gpukit.inc
$(B)/pic/gpukit.o: $(GK)/gpukit.c common/gpukit_kport.h
	@mkdir -p $(dir $@)
	$(CC) $(OPT) -g0 -fPIC -std=gnu11 -DKPORT_GPUKIT -Icommon -w -c $< -o $@
$(B)/pic/gkgl.o: $(GK)/gl/gkgl.c $(GEN)/gpukit_abi.h $(ROOT)/tools/mesa/armgl/armgl.h
	@mkdir -p $(dir $@)
	$(CC) $(OPT) -g0 -fPIC -std=gnu11 -I$(GEN) -I$(ROOT)/tools/mesa/armgl -I$(GK)/gl -w -c $< -o $@
$(B)/pic/emukit.o: $(EK)/emukit.c common/emukit_kport.h
	@mkdir -p $(dir $@)
	$(CC) $(OPT) -g0 -fPIC -std=gnu11 -fvisibility=hidden -DKPORT_EMUKIT -Icommon -Wall -Wno-unused-function -c $< -o $@
# (libkorin-gamepad, ou pas : les objets se refont quand ce choix change)
$(B)/common/.kgp-%:
	@mkdir -p $(dir $@)
	@rm -f $(B)/common/.kgp-*
	@touch $@
bin/libkorin-emukit.so: $(EK_PIC)
	@mkdir -p bin
	$(CXX) -shared $(OPT) -pthread $^ -Wl,-soname,libkorin-emukit.so $(WRAP) $(LIBS) $(KGPLB) $(GLLB) -o $@
	strip --strip-unneeded $@

define EMU_RULES
$(B)/$(1)/%.o: $(SRC)/apps/$(1)/%.cpp $(GEN)/emukit_abi.h $(wildcard $(SRC)/apps/$(1)/*/*.h $(SRC)/apps/$(1)/*/*.inc)
	@mkdir -p $$(dir $$@)
	$(CXX) $(EMU_F) -I$(SRC)/apps/$(1) -c $$< -o $$@
bin/$(1): $(patsubst $(SRC)/apps/$(1)/%.cpp,$(B)/$(1)/%.o,$(wildcard $(SRC)/apps/$(1)/*.cpp $(SRC)/apps/$(1)/*/*.cpp)) bin/libkorin-emukit.so
	@mkdir -p bin
	$(CXX) $(OPT) -pthread $$(filter %.o,$$^) -Lbin -lkorin-emukit '-Wl,-rpath,$$$$ORIGIN' $(KGPRL) -o $$@
	strip $$@
endef
$(foreach e,$(EMUS),$(eval $(call EMU_RULES,$(e))))

# ---- Nintendo 3DS (src/apps/n3dsemu) : l'ARM11 recompile (vers A64 sur le Pi, x86-64 sur le PC), le PICA200 par GlKit
# (n3ds_gl.cpp, -DN3DS_ARMPI : le GPU par Mesa, sinon le rendu logiciel) ; comme tools/emu/build.sh et tools/pc/apps.sh
# (le Pi : les boucles de n3ds_kern.S ; le PC : -mssse3, les permutations des vertex shaders en un PSHUFB)
N3      := $(SRC)/apps/n3dsemu
ARCH    := $(shell uname -m)
N3_F    := $(COMMON) -std=gnu++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -w -O3 -fno-math-errno -fno-trapping-math 	-DN3DS_ARMPI -I$(EK)/include -I$(ROOT)/tools/mesa/armgl -I$(N3)
N3_OBJ  := $(patsubst $(N3)/%.cpp,$(B)/n3dsemu/%.o,$(wildcard $(N3)/*.cpp $(N3)/n3ds/*.cpp))
ifeq ($(ARCH),x86_64)
N3_F    += -mssse3
else
N3_OBJ  += $(B)/n3dsemu/n3ds/n3ds_kern.o
endif
$(B)/n3dsemu/%.o: $(N3)/%.cpp $(GEN)/emukit_abi.h $(wildcard $(N3)/n3ds/*.h)
	@mkdir -p $(dir $@)
	$(CXX) $(N3_F) -c $< -o $@
$(B)/n3dsemu/%.o: $(N3)/%.S
	@mkdir -p $(dir $@)
	$(CC) -c $< -o $@
bin/n3dsemu: $(N3_OBJ) bin/libkorin-emukit.so
	@mkdir -p bin
	$(CXX) $(OPT) -pthread $(filter %.o,$^) -Lbin -lkorin-emukit '-Wl,-rpath,$$ORIGIN' $(KGPRL) $(GLLB) -o $@
	strip $@

# ---- Nintendo 64 (src/apps/n64emu) : le coeur C++ (-DN64_CPP : n64emu.asm, le N64 du Pi sous Korin, est en FASMARM) et
# son recompilateur (A64 sur le Pi, x86-64 sur le PC) ; les images par GpuKit sur GlKit (-DN64_GPUKIT : le GPU, Mesa),
# sinon le rendu logiciel (bas3d.h)
N64     := $(SRC)/apps/n64emu
N64_F   := $(COMMON) -std=gnu++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -w -O2 -ffp-contract=off -DN64_CPP \
	-DN64_GPUKIT -I$(EK)/include -I$(GEN) -I$(GK)/gl -I$(N64)
N64_OBJ := $(patsubst $(N64)/%.cpp,$(B)/n64emu/%.o,$(wildcard $(N64)/*.cpp $(N64)/n64/*.cpp))
$(B)/n64emu/%.o: $(N64)/%.cpp $(GEN)/emukit_abi.h $(GEN)/gpukit_abi.h $(wildcard $(N64)/*.h $(N64)/n64/*.h)
	@mkdir -p $(dir $@)
	$(CXX) $(N64_F) -c $< -o $@
bin/n64emu: $(N64_OBJ) bin/libkorin-emukit.so
	@mkdir -p bin
	$(CXX) $(OPT) -pthread $(filter %.o,$^) -Lbin -lkorin-emukit '-Wl,-rpath,$$ORIGIN' $(KGPRL) $(GLLB) -o $@
	strip $@

# ---- GameCube (src/apps/gcemu) : le Gekko recompile (vers A64 sur le Pi, x86-64 sur le PC), le GX par GlKit sur un
# thread a lui, montre par armgl_window (une sous-surface Wayland : l'image du GPU sans copie) ; les boucles du GX en C++
# (gx_asm.asm est en FASMARM, pour Korin seulement : sans GX_ASM) ; RVZ / WIA par la zstd du systeme
GC      := $(SRC)/apps/gcemu
GC_F    := $(COMMON) -std=gnu++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -w -O3 -ffp-contract=off 	-I$(EK)/include -I$(ROOT)/tools/mesa/armgl -I$(GC) $(shell pkg-config --cflags libzstd)
GC_OBJ  := $(patsubst $(GC)/%.cpp,$(B)/gcemu/%.o,$(wildcard $(GC)/*.cpp $(GC)/gc/*.cpp))
$(B)/gcemu/%.o: $(GC)/%.cpp $(GEN)/emukit_abi.h $(wildcard $(GC)/*.h $(GC)/gc/*.h)
	@mkdir -p $(dir $@)
	$(CXX) $(GC_F) -c $< -o $@
bin/gcemu: $(GC_OBJ) bin/libkorin-emukit.so
	@mkdir -p bin
	$(CXX) $(OPT) -pthread $(filter %.o,$^) -Lbin -lkorin-emukit '-Wl,-rpath,$$ORIGIN' $(KGPRL) $(GLLB) $(shell pkg-config --libs libzstd) -o $@
	strip $@

# ---- Game Library (src/apps/gamelib) : le lanceur des emulateurs, UIKit sans le son, les manettes (kport_pads.cpp) ;
# /apps/<emu>.app/main -> bin/<emu> (korin_paths.cpp), lance par f_spawn (gamelib/linux_main.cpp)
GL      := $(SRC)/apps/gamelib
GL_OBJ  := $(B)/gamelib/main.o $(B)/gamelib/linux_main.o $(UI_OBJ) $(B)/common/korin_paths.o 	$(B)/common/korin_thread.o $(B)/common/korin_sys.o $(B)/common/kport_pads.o
$(B)/common/kport_pads.o: common/kport_pads.cpp $(HDRS) $(B)/common/.kgp-$(or $(KGP),0)
	@mkdir -p $(dir $@)
	$(CXX) $(COMMON) $(SHIMF) $(KGPCF) -c $< -o $@
$(B)/gamelib/main.o: $(GL)/main.cpp $(SRC)/inc/gamepad.h common/include/armpi/kit.h $(HDRS)
	@mkdir -p $(dir $@)
	$(CXX) $(COMMON) $(APPF) -Dmain=kport_app_main -c $< -o $@
$(B)/gamelib/linux_main.o: gamelib/linux_main.cpp common/include/armpi/kit.h $(HDRS)
	@mkdir -p $(dir $@)
	$(CXX) $(COMMON) $(APPF) -c $< -o $@
bin/gamelib: $(GL_OBJ)
	@mkdir -p bin
	$(CXX) $(OPT) -pthread $^ $(WRAP) $(LIBS) $(KGPLB) $(KGPRL) -o $@
	strip $@

clean:
	rm -rf $(B)

.PHONY: all clean emus
