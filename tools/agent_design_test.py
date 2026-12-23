"""Offline checks for the built-in playbook and the two Bridge guide entry points.

Run python tools/agent_design_test.py. Sessions and FX status reads use local fixtures.
No instance, provider credentials, or installed Bridge are needed.
"""
import contextlib
import contextvars
import io
import json
import os
from pathlib import Path
import unittest
from unittest.mock import Mock, call, patch

import errasynth_mcp as bridge
import gen_agent_embedded
import validate_agent_docs as docs


AI = Path(docs.AGENT_DIR)
URI = "errasynth://guide/design"
LOOKUP = "list_modulation_destinations"
COMMON = {"readout", "list_parameters", "list_modulation_connections",
          "connect_modulation", "set_modulation"}


def resource(method, **params):
    stream = io.StringIO()
    with contextlib.redirect_stdout(stream):
        bridge.handle({"jsonrpc": "2.0", "id": 1, "method": method, "params": params})
    return json.loads(stream.getvalue())["result"]


def session(*args, effect=False):
    # Keep the Bridge's pinned client and target out of the next test.
    stream = io.StringIO()
    with patch.object(bridge.osx, "Client") as client, contextlib.redirect_stdout(stream):
        client.return_value.hello.return_value = {
            "instanceId": "test", "capabilities": {"oscillators": not effect}}
        code = contextvars.Context().run(bridge.run_session, ["12345", "test", *args])
    if code:
        raise AssertionError(stream.getvalue())
    return json.loads(stream.getvalue())


class DesignGuides(unittest.TestCase):
    def test_capture_matches_surface(self):
        caps = {"listen": True, "oscillators": True}
        with patch.dict(os.environ, ERRASYNTH_HEARING="0"):
            self.assertFalse(bridge.feedback_levels(caps)["liveCapture"])
        with patch.dict(os.environ, ERRASYNTH_HEARING="1"):
            self.assertTrue(bridge.feedback_levels(caps)["liveCapture"])
            self.assertFalse(bridge.feedback_levels({})["liveCapture"])
            token = bridge._session_client.set(Mock())
            try:
                result = bridge.feedback_levels(caps)
                self.assertFalse(result["liveCapture"])
                self.assertIn("REC > OUT", result["level3"])
                self.assertNotIn("listen", session("--help")["tools"])
            finally:
                bridge._session_client.reset(token)

            # Older FX binaries advertised listen without producing frames.
            fx = dict(caps, oscillators=False)
            self.assertFalse(bridge.feedback_levels(fx)["liveCapture"])
            with patch.object(bridge, "get_client") as get:
                get.return_value.hello.return_value = {"capabilities": fx}
                with self.assertRaises(bridge.osx.ErraSynthError) as err:
                    bridge.tool_listen({"wav": "unused.wav"})
                self.assertEqual(err.exception.code, "UNSUPPORTED")
                get.return_value.listen_to_wav.assert_not_called()

    def test_audition_guide(self):
        text = session("--guide", "feedback")["guide"]
        self.assertEqual(text, resource("resources/read", uri="errasynth://guide/feedback")["contents"][0]["text"])
        for term in ("同一段 MIDI", "恒定增益", "REC > OUT", "feedback.liveCapture", "宿主录制"):
            self.assertIn(term, text)
        system = (AI / "prompts/system.md").read_text(encoding="utf-8")
        self.assertIn("same phrase at matched loudness", system)
        self.assertIn("REC > OUT", system)

    def test_curve_coordinates(self):
        def body(path):
            return " ".join((AI / "skills" / path).read_text(encoding="utf-8").split())

        manual = body("explanation/modulation.md")
        fx = body("howto/shape_with_fx.md")
        for tool in ("lfo_shape", "mod_curve"):
            self.assertIn(tool, manual)
            self.assertIn(tool, fx)
        for text in ("op=preview", "y = 1 - desired output", "Level 0 is low and 1 is high"):
            self.assertIn(text, manual)

    def test_playbook(self):
        table = gen_agent_embedded.build()
        manifest = json.loads((AI / "agent_manifest.json").read_text(encoding="utf-8"))
        files = {d["id"]: d["file"] for d in manifest["docs"]}

        def document(name):
            path = files[name]
            self.assertIn(f'"{name}", BinaryData::{docs.symbol_for(path)},', table)
            return docs.parse_doc(path, (AI / path).read_text(encoding="utf-8-sig"))

        playbook = document("shape_with_fx")
        self.assertTrue(playbook["when"])
        for name in ("system", "refine", "route_sample", "route_build", "route_borrow"):
            text = document(name)["body"]
            self.assertIn("`load_skill` shape_with_fx", text, name)
            self.assertNotIn("delay_dry_wet", text, name)
        self.assertIn("dry", document("route_sample")["body"].lower())
        self.assertIn("effectChain.order", document("globals")["body"])
        text = " ".join(playbook["body"].lower().split())
        for term in ("tempo", "per voice", "global macro", "same velocity", "built-in lfo",
                     "static", "dry", "chords", "single note", "listening", "delay_dry_wet",
                     "effectchain.order", "drag", "never write", "mod_destinations",
                     "shared source", "`load_skill` globals", "on refusal"):
            self.assertIn(term, text)
        self.assertNotIn("order is fixed", text)

    def test_design_choices_and_playable_controls(self):
        def body(path):
            return " ".join((AI / path).read_text(encoding="utf-8-sig").split())

        system = body("prompts/system.md")
        build = body("skills/howto/route_build.md")
        playbook = body("skills/howto/shape_with_fx.md")
        for term in ("default to playable design", "close match", "exploration", "targeted edit"):
            self.assertIn(term, system)
        self.assertNotIn("one or two links", (system + build).lower())
        self.assertIn("single frame", build)
        self.assertIn("restore the starting value", playbook)
        self.assertIn("level compensation", playbook)
        guide = resource("resources/read", uri=URI)["contents"][0]["text"]
        self.assertIn("补偿电平", guide)
        for term in ("可演奏设计（默认）", "精确复刻", "创意探索", "局部修改",
                     "单帧", "折返", "恢复原值", "CC1", "仅学习时不加载覆盖"):
            self.assertIn(term, guide)
        for term in ("osc_1_wave_frame", "distortion_drive", "eq_band_cutoff",
                     "macro_control_1", "mod_wheel"):
            self.assertIn(term, playbook)
            self.assertIn(term, guide)

    def test_source_choices_and_oscillator_slots(self):
        def body(path):
            return " ".join((AI / "skills" / path).read_text(encoding="utf-8-sig").split())

        osc = body("reference/oscillators.md")
        build = body("howto/route_build.md")
        guide = resource("resources/read", uri=URI)["contents"][0]["text"]
        for term in ("OSC 1 takes 2/3", "OSC 2 takes 1/3", "OSC 3 takes 1/2",
                     "FM<-OscA", "distortion_type", "osc_1_distortion_type"):
            self.assertIn(term, osc)
        for term in ("FM", "detuning", "formants", "fixed wave", "load_skill` oscillators"):
            self.assertIn(term, build)
        self.assertLess(guide.index("先选合成方法"), guide.index("选择波表路线"))
        for term in ("OSC 1 对应 2/3", "OSC 2 对应 1/3", "OSC 3 对应 1/2",
                     "失谐", "共振峰", "空闲宏", "控件编号", "未测范围", "峰值"):
            self.assertIn(term, guide)

    def test_fx_route_warnings(self):
        chain = {"order": ["distortion", "filter_fx", "reverb", "delay"],
                 "enabled": ["distortion", "reverb"], "bypassed": False}
        source = "lfo_1"

        def route(target, **flags):
            return {"source": source, "destination": target, **flags}

        routes = [
            route("distortion_drive", active=True, bypass=False),
            route("delay_dry_wet", active=True),
            route("filter_fx_cutoff", active=False, bypass=True),
            route("reverb_chorus_amount", active=True, bypass=True),
            route("filter_1_cutoff", active=False),
            route("osc_1_distortion_amount", bypass=True),
        ]
        expected = [
            route("delay_dry_wet", issues=["effectOff"]),
            route("filter_fx_cutoff", issues=["effectOff", "routeBypassed", "zeroDepth"]),
            route("reverb_chorus_amount", issues=["routeBypassed"]),
        ]
        self.assertEqual(bridge._fx_checks(chain, routes), expected)
        self.assertEqual(bridge._fx_checks(dict(chain, bypassed=True), routes[:1]),
                         [route("distortion_drive", issues=["pluginBypassed"])])
        for partial in (None, {}, {"order": ["delay"]}, {"order": ["delay"], "enabled": [None]}):
            self.assertEqual(bridge._fx_checks(partial, routes[1:2]), [])
        self.assertEqual(bridge._fx_checks(chain, None), [])

    def test_incomplete_routes_do_not_reuse_warnings(self):
        client = Mock()
        client.readout.return_value = {"effectChain": {"order": ["delay"], "enabled": []}}
        caps = {"oscillators": False}
        for invalid in (None, [{}], [{"source": "lfo_1", "destination": None}],
                        bridge.osx.ErraSynthError("Busy", "BUSY")):
            info = {"design": {}}
            client.mod_list.side_effect = [[{"source": "lfo_1", "destination": "delay_dry_wet"}], invalid]
            bridge._read_patch(client, caps, info, design=True)
            self.assertIn("fxChecks", info["design"])
            bridge._read_patch(client, caps, info, design=True)
            self.assertIsNone(info["routes"])
            self.assertEqual(info["unavailable"]["routes"], "BUSY" if isinstance(invalid, Exception) else "PROTOCOL")
            for key in ("connections", "sharedSources", "fxChecks"):
                self.assertNotIn(key, info["design"])

    def test_fx_checks_reuse_existing_reads(self):
        caps = {"oscillators": False, "effectChain": True}
        chain = {"order": ["delay"], "enabled": []}
        client = Mock()
        client.readout.return_value = {"effectChain": chain}
        client.mod_list.return_value = [{"source": "env_2", "destination": "delay_dry_wet",
                                         "active": True, "bypass": False}]
        info = {"design": {}}
        for enabled, expected in (([], True), (["delay"], False)):
            chain["enabled"] = enabled
            client.reset_mock()
            bridge._read_patch(client, caps, info, design=True)
            self.assertEqual("fxChecks" in info["design"], expected)
            self.assertEqual(client.method_calls, [call.mod_list(), call.readout("effect_chain_order")])
        client.readout.return_value = {}
        bridge._read_patch(client, caps, info, design=True)
        self.assertNotIn("fxChecks", info["design"])
        self.assertEqual(info["unavailable"]["effectChain"], "PROTOCOL")
        plain = {}
        bridge._read_patch(client, caps, plain)
        self.assertNotIn("design", plain)

    def test_fx_decision_guides(self):
        guide = resource("resources/read", uri=URI)["contents"][0]["text"]
        playbook = " ".join((AI / "skills/howto/shape_with_fx.md").read_text(encoding="utf8").split())
        for term in ("design.fxChecks", "pluginBypassed", "effectOff", "routeBypassed",
                     "zeroDepth", "反拍", "旁路新增连接", "加强后的固定设置", "重触发"):
            self.assertIn(term, guide)
        for term in ("DIRECT OUT", "distortion_drive", "eq_band_cutoff", "phaser_center"):
            self.assertIn(term, guide)
            self.assertIn(term, playbook)
        for term in ("existing accent LFO", "stronger static setting", "part to preserve", "retrigger"):
            self.assertIn(term, playbook)

    def test_guides_and_tool_availability(self):
        self.assertIn(URI, {r["uri"] for r in resource("resources/list")["resources"]})
        item, = resource("resources/read", uri=URI)["contents"]
        self.assertEqual(item["uri"], URI)
        text = item["text"]
        self.assertTrue(text.startswith("## 音色设计决策"))
        self.assertNotIn("## 先试这条波表路径", text)
        for term in ("design.sharedSources", "同力度", "全局宏", "声部", "内置 LFO",
                     "静态", "干声", "和弦", "无法听音", "delay_dry_wet", "拖动", "不要写入"):
            self.assertIn(term, text)

        for profile in ("full", "sound"):
            with patch.dict(os.environ, ERRASYNTH_PROFILE=profile):
                names = {tool["name"] for tool in resource("tools/list")["tools"]}
                self.assertTrue(COMMON <= names)
                self.assertEqual(LOOKUP in names, profile == "full")
                self.assertEqual(resource("resources/read", uri=URI)["contents"][0]["text"], text)
        for effect in (False, True):
            names = session("--help", effect=effect)["tools"]
            self.assertNotIn(LOOKUP, names)
            self.assertTrue(COMMON <= set(names))
            self.assertEqual(session("--guide", "design", effect=effect)["guide"], text)

        section = text.split("### 效果和运动跟谁走", 1)[1]
        full, compact = section.split("`--session`", 1)
        self.assertIn("完整 MCP", full)
        self.assertIn(LOOKUP, full)
        self.assertNotIn(LOOKUP, compact)
        for term in ("sound", "连接被拒", "停止写入", "静态方案", *sorted(COMMON - {"readout"})):
            self.assertIn(term, compact)


if __name__ == "__main__":
    unittest.main(verbosity=2)
