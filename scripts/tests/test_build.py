import importlib.util
import json
import re
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("build", ROOT / "scripts/build.py")
build = importlib.util.module_from_spec(SPEC)
assert SPEC.loader is not None
SPEC.loader.exec_module(build)

BOARD = "esp32s3-lcd-ui"
BOARD_CONFIG = "CONFIG_BOARD_TYPE_ESP32S3_LCD_UI"


def read_defaults(path):
    values = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        if line.startswith("CONFIG_") and "=" in line:
            key, value = line.split("=", 1)
            values[key] = value
    return values


class VariantTests(unittest.TestCase):
    def test_single_variant_is_listed(self):
        variants = build._collect_variants(idf_version=(6, 0, 1))
        self.assertEqual([variant["board"] for variant in variants], [BOARD])
        variant = variants[0]
        self.assertEqual(variant["type"], BOARD)
        self.assertEqual(variant["target"], "esp32s3")
        self.assertEqual(variant["config"], BOARD_CONFIG)
        self.assertEqual(variant["name"], BOARD)
        self.assertEqual(variant["full_name"], BOARD)
        self.assertEqual(variant["display_name"], "ESP32-S3 LCD UI (1.77寸 ST7735 + LCD20 界面)")

    def test_board_resolution_matches_cmake(self):
        self.assertTrue(build._board_type_exists(BOARD))
        self.assertEqual(
            build._resolve_board_config(BOARD, "esp32s3", []),
            BOARD_CONFIG,
        )

    def test_only_supported_board_directory_exists(self):
        boards = sorted(
            path.parent.relative_to(ROOT / "main/boards").as_posix()
            for path in (ROOT / "main/boards").rglob("config.json")
        )
        self.assertEqual(boards, [BOARD])

    def test_every_config_declares_a_known_board(self):
        for config_path in (ROOT / "main/boards").rglob("config.json"):
            config = json.loads(config_path.read_text(encoding="utf-8"))
            board = config_path.parent.relative_to(ROOT / "main/boards").as_posix()
            self.assertEqual(build._get_reported_type(config), config["type"])
            self.assertTrue(build._board_type_exists(board), config_path)
            self.assertNotIn("board_name", config, config_path)
            self.assertNotIn("release_name", config, config_path)


class BoardMenuTests(unittest.TestCase):
    def test_board_choice_only_contains_the_supported_board(self):
        kconfig = (ROOT / "main/Kconfig.projbuild").read_text(encoding="utf-8")
        choice = kconfig.split("choice BOARD_TYPE\n", 1)[1].split(
            "endchoice\n", 1
        )[0]
        symbols = re.findall(
            r"^\s*config (BOARD_TYPE_[A-Za-z0-9_]+)\s*$", choice, re.MULTILINE
        )
        self.assertEqual(symbols, ["BOARD_TYPE_ESP32S3_LCD_UI"])
        self.assertIn(
            "default BOARD_TYPE_ESP32S3_LCD_UI if IDF_TARGET_ESP32S3", choice
        )

    def test_cmake_selects_the_supported_board(self):
        cmake = (ROOT / "main/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("if(CONFIG_BOARD_TYPE_ESP32S3_LCD_UI)", cmake)
        self.assertIn('set(BOARD_DIR "esp32s3-lcd-ui")', cmake)
        self.assertEqual(cmake.count("set(BOARD_DIR "), 1)


class BuildOptionTests(unittest.TestCase):
    def build_entry(self):
        config = json.loads(
            (ROOT / "main/boards" / BOARD / "config.json").read_text(
                encoding="utf-8"
            )
        )
        return config["builds"][0]

    def test_options_resolve_against_trimmed_kconfig(self):
        definitions = build._build_option_definitions(
            BOARD, "esp32s3", BOARD_CONFIG, self.build_entry()
        )
        by_key = {definition["key"]: definition for definition in definitions}
        self.assertEqual(
            set(by_key),
            {"display_model", "display_style", "multiline_chat", "wifi_provisioning"},
        )
        self.assertEqual(
            [item["value"] for item in by_key["display_model"]["choices"]],
            ["LCD_ST7735_128X160"],
        )
        self.assertEqual(by_key["display_model"]["default"], "LCD_ST7735_128X160")
        self.assertEqual(by_key["display_style"]["default"], "wechat")
        self.assertEqual(
            [item["value"] for item in by_key["display_style"]["choices"]],
            ["default", "wechat"],
        )
        self.assertEqual(by_key["wifi_provisioning"]["default"], "hotspot")

    def test_language_and_wake_word_are_not_board_config_options(self):
        for option in self.build_entry().get("sdkconfig_append", []):
            self.assertFalse(
                option.startswith("CONFIG_LANGUAGE_")
                or option.startswith("CONFIG_SR_WN_"),
                option,
            )

    def test_board_config_does_not_repeat_project_defaults(self):
        base_defaults = read_defaults(ROOT / "sdkconfig.defaults")
        for option in self.build_entry().get("sdkconfig_append", []):
            key, _, value = option.partition("=")
            if key.startswith("CONFIG_ESPTOOLPY_FLASHSIZE_"):
                self.assertNotEqual(base_defaults.get(key), value, option)
            elif key == "CONFIG_PARTITION_TABLE_CUSTOM_FILENAME":
                self.assertNotEqual(base_defaults.get(key), value, option)


class DefaultsTests(unittest.TestCase):
    def test_partition_and_flash_defaults(self):
        base_defaults = read_defaults(ROOT / "sdkconfig.defaults")
        self.assertEqual(base_defaults["CONFIG_ESPTOOLPY_FLASHSIZE_16MB"], "y")
        self.assertEqual(
            base_defaults["CONFIG_PARTITION_TABLE_CUSTOM_FILENAME"],
            '"partitions/v2/16m.csv"',
        )
        self.assertTrue((ROOT / "partitions/v2/16m.csv").is_file())
        self.assertEqual(
            sorted(path.name for path in (ROOT / "partitions/v2").iterdir()),
            ["16m.csv"],
        )

    def test_target_and_board_defaults_are_the_supported_configuration(self):
        target_defaults = read_defaults(ROOT / "sdkconfig.defaults.esp32s3")
        self.assertEqual(target_defaults["CONFIG_USE_CUSTOM_WAKE_WORD"], "y")
        self.assertEqual(target_defaults["CONFIG_SR_MN_CN_MULTINET7_QUANT"], "y")
        self.assertEqual(target_defaults["CONFIG_SR_WN_WN9_NIHAOXIAOZHI_TTS"], "n")
        self.assertEqual(target_defaults["CONFIG_CUSTOM_WAKE_WORD"], '"ni hao xiao zhi"')
        self.assertEqual(target_defaults["CONFIG_CUSTOM_WAKE_WORD_DISPLAY"], '"你好小智"')
        self.assertEqual(target_defaults["CONFIG_CUSTOM_WAKE_WORD_THRESHOLD"], "20")

        board_defaults = read_defaults(
            ROOT / "main/boards" / BOARD / "sdkconfig.defaults"
        )
        self.assertEqual(board_defaults[f"CONFIG_{BOARD_CONFIG[7:]}"], "y")
        self.assertEqual(board_defaults["CONFIG_LCD_ST7735_128X160"], "y")
        self.assertEqual(board_defaults["CONFIG_LCD_UI_COMPACT"], "y")
        self.assertEqual(board_defaults["CONFIG_USE_WECHAT_MESSAGE_STYLE"], "y")
        self.assertEqual(board_defaults["CONFIG_SPIRAM_MODE_QUAD"], "y")
        self.assertEqual(board_defaults["CONFIG_SPIRAM_SPEED_80M"], "y")
        self.assertEqual(board_defaults["CONFIG_DISABLE_APP_OTA"], "y")


class SelectionTests(unittest.TestCase):
    def test_board_and_core_changes_select_the_board(self):
        variants = build._collect_variants()
        for path in (
            "main/boards/esp32s3-lcd-ui/config.h",
            "main/boards/common/board.cc",
            "main/application.cc",
            "partitions/v2/16m.csv",
            "scripts/build.py",
        ):
            with self.subTest(path=path):
                self.assertEqual(
                    build._select_variants_for_changes(variants, [path]), variants
                )

    def test_docs_only_selects_nothing(self):
        variants = build._collect_variants()
        self.assertEqual(
            build._select_variants_for_changes(variants, ["README.md"]), []
        )


if __name__ == "__main__":
    unittest.main()
