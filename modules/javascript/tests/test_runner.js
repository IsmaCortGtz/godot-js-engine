import { Node2D as GNode2D, Vector2 as GVec2 } from "godot";
import { addNumbers, MAGIC_NUMBER } from "./math_mod.js";
import TSBase from "./ts_base.ts";

export default class TestRunner extends Node2D {
    static exports = {
        exported_speed: 100.0,
        exported_name: "default",
    };

    static signals = {
        custom_ping: ["msg"],
    };

    static onready = {
        child_label: "ChildLabel",
        gd_node: "GDNode",
    };

    passed = 0;
    failed = 0;
    frames = 0;
    async_done = false;
    timer_fired = false;
    finished = false;

    assert(cond, label) {
        if (cond) {
            this.passed++;
        } else {
            this.failed++;
            console.error("[FAIL] " + label);
        }
    }

    js_multiply(a, b) {
        return a * b;
    }

    _ready() {
        console.log("=== QuickJS JS/TS Test Suite Start ===");

        // 1. Variant value types
        const v1 = new Vector2(3, 4);
        const v2 = new Vector2(1, 2);
        this.assert(Math.abs(v1.length() - 5.0) < 0.001, "Vector2.length()");
        const v3 = v1.add(v2);
        this.assert(v3.x === 4 && v3.y === 6, "Vector2.add()");
        this.assert(Vector2.UP.y === -1, "Vector2.UP constant");

        const vec3 = new Vector3(1, 2, 3);
        this.assert(vec3.dot(new Vector3(4, 5, 6)) === 32, "Vector3.dot()");

        const col = Color.red;
        this.assert(col.r === 1 && col.g === 0 && col.b === 0, "Color.red constant");
        const col8 = Color8(255, 128, 0, 255);
        this.assert(col8.r > 0.99 && col8.g > 0.49 && col8.g < 0.51, "Color8()");

        const rect = new Rect2(10, 20, 30, 40);
        this.assert(rect.has_point(new Vector2(15, 25)), "Rect2.has_point()");

        const t2d = new Transform2D();
        this.assert(t2d.get_origin().x === 0, "Transform2D.get_origin()");

        const basis = new Basis();
        this.assert(basis.x.x === 1, "Basis.x.x");

        const quat = new Quat(0, 0, 0, 1);
        this.assert(quat.w === 1, "Quat.w");

        const plane = new Plane(0, 1, 0, 0);
        this.assert(plane.distance_to(new Vector3(0, 5, 0)) === 5, "Plane.distance_to()");

        const aabb = new AABB(new Vector3(0, 0, 0), new Vector3(2, 2, 2));
        this.assert(aabb.has_point(new Vector3(1, 1, 1)), "AABB.has_point()");

        const tr = new Transform();
        this.assert(tr.origin.x === 0, "Transform.origin");

        const np = new NodePath("ChildLabel");
        this.assert(np.get_name(0) === "ChildLabel", "NodePath.get_name()");

        // Pool arrays
        const pba = PoolByteArray([1, 2, 3, 4]);
        this.assert(pba.length === 4 && pba[2] === 3, "PoolByteArray");

        // 2. ClassDB, inheritance, constructors, .new(), constants, enums
        const n1 = new Node2D();
        const n2 = Node2D.new();
        this.assert(n1 instanceof Node2D, "new Node2D() instanceof Node2D");
        this.assert(n1 instanceof Node, "new Node2D() instanceof Node");
        this.assert(n1 instanceof GodotObject, "new Node2D() instanceof GodotObject");
        this.assert(n2 instanceof Node2D, "Node2D.new() instanceof Node2D");
        this.assert(is_instance_valid(n1), "is_instance_valid(n1)");
        n1.free();
        n2.free();
        this.assert(!is_instance_valid(n1), "is_instance_valid after free()");

        // Verify freed object throws ReferenceError
        let threw = false;
        try {
            const _x = n1.position;
        } catch (e) {
            threw = true;
        }
        this.assert(threw, "Freed object property access throws ReferenceError");

        // 3. Singletons & GlobalConstants
        this.assert(Engine.get_version_info().major === 3, "Engine.get_version_info().major === 3");
        this.assert(typeof OS.get_name() === "string", "OS.get_name() is string");
        this.assert(OK === 0, "GlobalConstant OK === 0");
        this.assert(KEY_SPACE === 32, "GlobalConstant KEY_SPACE === 32");
        this.assert(TYPE_VECTOR2 === 5, "GlobalConstant TYPE_VECTOR2 === 5");
        this.assert(Math.abs(PI - 3.14159265) < 0.0001, "PI constant");
        this.assert(Math.abs(TAU - 6.28318530) < 0.0001, "TAU constant");

        // 4. Built-in functions
        this.assert(lerp(0, 10, 0.5) === 5, "lerp()");
        this.assert(clamp(15, 0, 10) === 10, "clamp()");
        this.assert(Math.abs(deg2rad(180) - PI) < 0.0001, "deg2rad()");
        this.assert(str("a", 1, "b") === "a1b", "str()");
        this.assert(godot.typeof(new Vector2()) === TYPE_VECTOR2, "godot.typeof()");
        // TS Autoload checks
        const al = this.get_node("/root/TSAutoload");
        this.assert(al !== null, "TSAutoload exists");
        this.assert(al.add_score(50) === 50, "TSAutoload.add_score()");
        this.assert(al.get_state() === 5, "TSAutoload enum GameState.Playing === 5");
        this.assert(al.format_generic("hi") === "val=hi", "TSAutoload generic method");
        this.assert(al.compute_with_as(21) === 42, "TSAutoload 'as number'");
        const serialized = var2str(new Vector2(7, 8));
        const restored = str2var(serialized);
        this.assert(restored.x === 7 && restored.y === 8, "var2str / str2var roundtrip");
        const bytes = var2bytes({ hello: "world" });
        const from_bytes = bytes2var(bytes);
        this.assert(from_bytes.hello === "world", "var2bytes / bytes2var roundtrip");
        this.assert(range(4).length === 4, "range()");
        this.assert(parse_json('{"k":123}').k === 123, "parse_json()");

        // 5. ES Modules ("godot" & relative JS & TS)
        this.assert(typeof GNode2D === "function", "import { Node2D } from 'godot'");
        this.assert(typeof GVec2 === "function", "import { Vector2 } from 'godot'");
        this.assert(addNumbers(10, 32) === 42 && MAGIC_NUMBER === 1337, "import from relative .js");

        // 6. Exported properties overridden by Main.tscn + @onready
        this.assert(this.exported_speed === 321.5, "exported_speed overridden by Main.tscn");
        this.assert(this.exported_name === "default", "exported_name keeps default");
        this.assert(this.child_label instanceof Label && this.child_label.text === "hello", "static onready ChildLabel");
        this.assert(this.$("ChildLabel").text === "hello", "Node.$() helper");

        // 7. TypeScript inheritance & features
        const tsInst = new TSBase();
        this.assert(tsInst instanceof TSBase, "new TSBase()");
        this.assert(tsInst.get_greeting() === "Hi from TS", "TS method & param property");
        tsInst.free();

        // 8. Cross-language interop (JS <-> GDScript)
        this.assert(this.gd_node.gd_value === 42, "Read GDScript property from JS");
        this.assert(this.gd_node.gd_add(19, 23) === 42, "Call GDScript method from JS");
        this.assert(this.gd_node.call_js_node(this) === 42, "GDScript calls JS method");

        // 9. DTS generator verification
        const dts_err = generate_dts("res://generated_godot.d.ts");
        this.assert(dts_err === OK, "generate_dts('res://generated_godot.d.ts')");
        const f = new File();
        if (f.open("res://generated_godot.d.ts", File.READ) === OK) {
            const txt = f.get_as_text();
            f.close();
            this.assert(txt.length > 50000, "godot.d.ts size > 50KB");
            this.assert(txt.includes("declare class Node2D extends CanvasItem"), "godot.d.ts has Node2D");
            this.assert(txt.includes("declare class Vector2"), "godot.d.ts has Vector2");
            this.assert(txt.includes("declare const Input:"), "godot.d.ts has Input singleton");
        } else {
            this.assert(false, "Open generated_godot.d.ts");
        }

        // 10. Regression test: GC'd child wrapper + freed parent must never corrupt newly spawned live node bindings
        const live_nodes = [];
        for (let i = 0; i < 12; i++) {
            const area = new Area2D();
            const shape = new CollisionShape2D();
            area.add_child(shape);
            this.add_child(area);
            live_nodes.push(area);
            // Force allocations to trigger GC of temporary shape wrappers
            const tmp = [];
            for (let j = 0; j < 200; j++) tmp.push({ j });
        }
        // Free first half, spawn more, verify second half is still writable
        for (let i = 0; i < 6; i++) {
            live_nodes[i].free();
        }
        for (let i = 0; i < 12; i++) {
            const extra = new Area2D();
            extra.rotation = 0.5;
            this.add_child(extra);
            extra.free();
        }
        let live_ok = true;
        for (let i = 6; i < 12; i++) {
            try {
                live_nodes[i].rotation = 1.25;
                if (!is_instance_valid(live_nodes[i])) live_ok = false;
            } catch (_e) {
                live_ok = false;
            }
            live_nodes[i].free();
        }
        this.assert(live_ok, "Live node bindings unaffected by GC'd child wrappers and freed siblings");

        // 11. Custom signal + await to_signal + setTimeout
        this.run_async_tests();

        // 11. Emit signal after short delay
        setTimeout(() => {
            this.timer_fired = true;
            this.emit_signal("custom_ping", "pong");
        }, 20);
    }

    async run_async_tests() {
        const payload = await to_signal(this, "custom_ping");
        this.assert(payload === "pong", "await to_signal(this, 'custom_ping')");
        this.async_done = true;
    }

    _process(delta) {
        if (this.finished) return;
        this.frames++;
        if (this.async_done && this.timer_fired || this.frames > 30) {
            this.finished = true;
            this.assert(this.timer_fired, "setTimeout fired");
            this.assert(this.async_done, "async to_signal completed");
            console.log(`=== Suite Finished: ${this.passed} passed, ${this.failed} failed ===`);
            OS.set_exit_code(this.failed === 0 ? 0 : 1);
            this.get_tree().quit();
        }
    }
}
