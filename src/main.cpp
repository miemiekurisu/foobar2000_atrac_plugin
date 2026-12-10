#include "album_art_atrac.h"
#include "input_atrac.h"

DECLARE_COMPONENT_VERSION(
    "ATRAC3 OMA input",
    "0.1.0",
    "ATRAC3 / ATRAC3plus OMA input with EA3 ID3v2.3 metadata and embedded cover art.\n"
    "Decoding is delegated to atrac3.exe from the atrac_coder_rs project.");

VALIDATE_COMPONENT_FILENAME("foo_input_atrac.dll");

static input_singletrack_factory_t<atrac_plugin::input_atrac> g_input_atrac_factory;
static service_factory_single_t<atrac_plugin::album_art_extractor_atrac>
    g_album_art_extractor_factory;
static service_factory_single_t<atrac_plugin::album_art_editor_atrac>
    g_album_art_editor_factory;

DECLARE_FILE_TYPE_EX("oma;ea3;oma3;at3;aa3", "ATRAC3 OMA file",
                     "ATRAC3 OMA files");
