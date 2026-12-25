#!/usr/bin/env python3
import sys
from pathlib import Path

HEADER_EDITS = (
    ("""	uint32_t add_meshlet_block(bool per_primitive);
""", """	uint32_t add_meshlet_block(bool per_primitive);

	struct MeshLanes
	{
		bool known = false;
		uint32_t mask = 0;
		uint32_t count = 1;
	};
	bool mesh_outputs_local = false;
	MeshLanes mesh_vertex_lanes;
	MeshLanes mesh_primitive_lanes;
	void localize_mesh_outputs();
	std::string mesh_output_index(const MeshLanes &lanes, uint32_t lane) const;
	std::string mesh_output_element(const MeshLanes &lanes, uint32_t lane, const char *index) const;
"""),
    ("""	// OpcodeHandler that scans for uses of sampled images
""", """	struct MeshOutputScanner : OpcodeHandler
	{
		struct Index
		{
			uint32_t plain;
			uint32_t masked;
			uint32_t mask;
			uint32_t offset;
		};
		struct Access
		{
			uint32_t variable;
			size_t word;
			Index index;
		};

		explicit MeshOutputScanner(CompilerMSL &compiler_)
		    : OpcodeHandler(compiler_), self(compiler_)
		{
		}

		bool handle(Op opcode, const uint32_t *args, uint32_t length) override;
		bool is_output(uint32_t id) const;
		bool is_literal(uint32_t id, uint32_t &value) const;

		CompilerMSL &self;
		std::unordered_map<uint32_t, Index> indices;
		std::unordered_set<uint32_t> pointers;
		SmallVector<Access> accesses;
	};

	// OpcodeHandler that scans for uses of sampled images
"""),
)

SCANNER = """bool CompilerMSL::MeshOutputScanner::is_output(uint32_t id) const
{
	auto *var = self.maybe_get<SPIRVariable>(id);
	return var && var->storage == StorageClassOutput;
}

bool CompilerMSL::MeshOutputScanner::is_literal(uint32_t id, uint32_t &value) const
{
	auto *constant = self.maybe_get<SPIRConstant>(id);
	if (!constant || constant->specialization)
		return false;
	auto &type = self.get<SPIRType>(constant->constant_type);
	if ((type.basetype != SPIRType::UInt && type.basetype != SPIRType::Int) || type.width != 32 ||
	    type.vecsize != 1 || type.columns != 1 || !type.array.empty())
		return false;
	value = constant->scalar();
	return true;
}

bool CompilerMSL::MeshOutputScanner::handle(Op opcode, const uint32_t *args, uint32_t length)
{
	switch (opcode)
	{
	case OpLoad:
	{
		if (is_output(args[2]))
			return false;
		if (self.maybe_get<SPIRVariable>(args[2]) && self.has_decoration(args[2], DecorationBuiltIn) &&
		    self.get_decoration(args[2], DecorationBuiltIn) == BuiltInLocalInvocationIndex)
			indices[args[1]] = { 1, 0, 0, 0 };
		return true;
	}

	case OpStore:
		return !is_output(args[0]);

	case OpCopyObject:
	{
		if (is_output(args[2]) || pointers.count(args[2]))
			return false;
		auto source = indices.find(args[2]);
		if (source != indices.end())
		{
			const auto index = source->second;
			indices[args[1]] = index;
		}
		return true;
	}

	case OpBitwiseAnd:
	{
		for (uint32_t side = 0; side < 2; side++)
		{
			auto value = indices.find(args[2 + side]);
			uint32_t mask = 0;
			if (value == indices.end() || !is_literal(args[3 - side], mask))
				continue;
			const uint32_t low = ~mask;
			const auto index = value->second;
			if (index.plain == 1 && index.masked == 0 && index.offset == 0 && low != 0 && (low & (low + 1)) == 0)
				indices[args[1]] = { 0, 1, mask, 0 };
		}
		return true;
	}

	case OpIAdd:
	{
		auto left = indices.find(args[2]);
		auto right = indices.find(args[3]);
		uint32_t value = 0;
		if (left != indices.end() && right != indices.end())
		{
			const auto a = left->second;
			const auto b = right->second;
			if (a.plain + b.plain <= 1 && a.masked + b.masked <= 1)
				indices[args[1]] = { a.plain + b.plain, a.masked + b.masked, a.mask | b.mask, a.offset + b.offset };
		}
		else if (left != indices.end() && is_literal(args[3], value))
		{
			auto index = left->second;
			index.offset += value;
			indices[args[1]] = index;
		}
		else if (right != indices.end() && is_literal(args[2], value))
		{
			auto index = right->second;
			index.offset += value;
			indices[args[1]] = index;
		}
		return true;
	}

	case OpAccessChain:
	case OpInBoundsAccessChain:
	{
		if (pointers.count(args[2]))
			pointers.insert(args[1]);
		if (!is_output(args[2]))
			return true;
		auto index = length >= 4 ? indices.find(args[3]) : indices.end();
		auto *begin = self.ir.spirv.data();
		if (index == indices.end() || args < begin || args + length > begin + self.ir.spirv.size())
			return false;
		accesses.push_back({ args[2], size_t(args - begin) + 3, index->second });
		pointers.insert(args[1]);
		return true;
	}

	case OpLine:
	case OpNoLine:
	case OpExtInst:
	case OpCompositeExtract:
	case OpCompositeInsert:
	case OpVectorShuffle:
		return true;

	default:
		for (uint32_t i = 0; i < length; i++)
			if (is_output(args[i]) || pointers.count(args[i]))
				return false;
		return true;
	}
}

void CompilerMSL::localize_mesh_outputs()
{
	MeshOutputScanner scanner(*this);
	if (!traverse_all_reachable_opcodes(get<SPIRFunction>(ir.default_entry_point), scanner))
		return;

	SmallVector<uint32_t> outputs;
	bool initialized = false;
	ir.for_each_typed_id<SPIRVariable>([&](uint32_t id, SPIRVariable &var) {
		if (var.storage != StorageClassOutput)
			return;
		outputs.push_back(id);
		if (var.initializer || get_variable_data_type(var).array.empty())
			initialized = true;
	});
	if (initialized)
		return;

	auto per_primitive = [&](uint32_t id) {
		return id == uint32_t(builtin_mesh_primitive_indices_id) || is_per_primitive_variable(get<SPIRVariable>(id));
	};
	MeshLanes vertex, primitive;
	SmallVector<uint32_t> access_lanes;
	for (auto &access : scanner.accesses)
	{
		auto &index = access.index;
		auto &lanes = per_primitive(access.variable) ? primitive : vertex;
		const uint32_t period = index.masked ? ~index.mask + 1 : 0;
		if (index.plain != 1 || (index.offset != 0 && index.offset != period))
			return;
		if (lanes.known && lanes.mask != index.mask)
			return;
		lanes.known = true;
		lanes.mask = index.mask;
		lanes.count = index.masked ? 2 : 1;
		access_lanes.push_back(index.offset ? 1 : 0);
	}

	const uint32_t uint_type = get_uint_type_id();
	const uint32_t constants = ir.increase_bound_by(2);
	set<SPIRConstant>(constants, uint_type, 0u, false);
	set<SPIRConstant>(constants + 1, uint_type, 1u, false);
	for (size_t i = 0; i < scanner.accesses.size(); i++)
		ir.spirv[scanner.accesses[i].word] = constants + access_lanes[i];

	for (uint32_t id : outputs)
	{
		const uint32_t types = ir.increase_bound_by(2);
		auto &var = get<SPIRVariable>(id);
		SPIRType array = get_variable_data_type(var);
		const TypeID element = array.self;
		array.array.back() = (per_primitive(id) ? primitive : vertex).count;
		array.array_size_literal.back() = true;
		array.storage = StorageClassPrivate;
		set<SPIRType>(types, array).self = element;
		SPIRType pointer = array;
		pointer.op = OpTypePointer;
		pointer.pointer = true;
		pointer.pointer_depth++;
		pointer.parent_type = types;
		set<SPIRType>(types + 1, pointer).self = element;
		if (has_decoration(id, DecorationBuiltIn))
		{
			const auto builtin = BuiltIn(get_decoration(id, DecorationBuiltIn));
			unset_decoration(id, DecorationBuiltIn);
			set_name(id, join("mesh_", CompilerGLSL::builtin_to_glsl(builtin, StorageClassOutput)));
		}
		var.basetype = types + 1;
		var.storage = StorageClassPrivate;
	}
	mesh_outputs_local = true;
	mesh_vertex_lanes = vertex;
	mesh_primitive_lanes = primitive;
}

string CompilerMSL::mesh_output_index(const MeshLanes &lanes, uint32_t lane) const
{
	if (!lanes.mask)
		return "gl_LocalInvocationIndex";
	return join("gl_LocalInvocationIndex + (gl_LocalInvocationIndex & ", lanes.mask, "u) + ", lane * (~lanes.mask + 1), "u");
}

string CompilerMSL::mesh_output_element(const MeshLanes &lanes, uint32_t lane, const char *index) const
{
	(void)lanes;
	return mesh_outputs_local ? join("[", lane, "u]") : join("[", index, "]");
}

"""

SOURCE_EDITS = (
    ("""		mesh_out_per_primitive = add_meshlet_block(true);
""", """		mesh_out_per_primitive = add_meshlet_block(true);
		localize_mesh_outputs();
"""),
    ("""			else if (is_builtin && is_mesh_shader())
""", """			else if (is_builtin && is_mesh_shader() && var.storage != StorageClassPrivate)
"""),
    ("""			else if (is_builtin && has_decoration(p_type->self, DecorationBlock))
			{
				// Get the pointee type
""", """			else if (is_builtin && var.storage != StorageClassPrivate && has_decoration(p_type->self, DecorationBlock))
			{
				// Get the pointee type
"""),
    ("""void CompilerMSL::emit_mesh_outputs()
""", SCANNER + """void CompilerMSL::emit_mesh_outputs()
"""),
    ("""	if (mesh_out_per_vertex != 0)
	{
		auto &type_vert = get<SPIRType>(mesh_out_per_vertex);

		if (num_invocations < mode.output_vertices)
""", """	for (uint32_t lane = 0; mesh_out_per_vertex != 0 && lane < mesh_vertex_lanes.count; lane++)
	{
		auto &type_vert = get<SPIRType>(mesh_out_per_vertex);
		const string element = mesh_output_element(mesh_vertex_lanes, lane, "spvVI");

		if (mesh_outputs_local)
		{
			begin_scope();
			statement("const uint spvVI = ", mesh_output_index(mesh_vertex_lanes, lane), ";");
			statement("if (spvVI < spvMeshSizes.x)");
		}
		else if (num_invocations < mode.output_vertices)
"""),
    ("""to_name(orig_var), "[spvVI]", access, ";");
				}
""", """to_name(orig_var), element, access, ";");
				}
"""),
    ("""			string value = join(to_name(orig_var), "[spvVI]", access);
""", """			string value = join(to_name(orig_var), element, access);
"""),
    ("""		statement("spvMesh.set_vertex(spvVI, spvV);");
		end_scope();
""", """		statement("spvMesh.set_vertex(spvVI, spvV);");
		end_scope();
		if (mesh_outputs_local)
			end_scope();
"""),
    ("""	if (mesh_out_per_primitive != 0 || builtin_mesh_primitive_indices_id != 0)
	{
		if (num_invocations < mode.output_primitives)
""", """	const bool has_primitives = mesh_out_per_primitive != 0 || builtin_mesh_primitive_indices_id != 0;
	for (uint32_t lane = 0; has_primitives && lane < mesh_primitive_lanes.count; lane++)
	{
		const string element = mesh_output_element(mesh_primitive_lanes, lane, "spvPI");

		if (mesh_outputs_local)
		{
			begin_scope();
			statement("const uint spvPI = ", mesh_output_index(mesh_primitive_lanes, lane), ";");
			statement("if (spvPI < spvMeshSizes.y)");
		}
		else if (num_invocations < mode.output_primitives)
"""),
    ("""		if (builtin_mesh_primitive_indices_id != 0)
		{
			if (mode.flags.get(ExecutionModeOutputTrianglesEXT))
""", """		if (builtin_mesh_primitive_indices_id != 0)
		{
			const string indices = join(to_name(builtin_mesh_primitive_indices_id), element);
			if (mode.flags.get(ExecutionModeOutputTrianglesEXT))
"""),
    ("""0u, gl_PrimitiveTriangleIndicesEXT[spvPI].x);");""", """0u, ", indices, ".x);");"""),
    ("""1u, gl_PrimitiveTriangleIndicesEXT[spvPI].y);");""", """1u, ", indices, ".y);");"""),
    ("""2u, gl_PrimitiveTriangleIndicesEXT[spvPI].z);");""", """2u, ", indices, ".z);");"""),
    ("""0u, gl_PrimitiveLineIndicesEXT[spvPI].x);");""", """0u, ", indices, ".x);");"""),
    ("""1u, gl_PrimitiveLineIndicesEXT[spvPI].y);");""", """1u, ", indices, ".y);");"""),
    ("""spvPI, gl_PrimitivePointIndicesEXT[spvPI]);");""", """spvPI, ", indices, ");");"""),
    ("""				string value = join(to_name(orig_var), "[spvPI]", access);
""", """				string value = join(to_name(orig_var), element, access);
"""),
    ("""			statement("spvMesh.set_primitive(spvPI, spvP);");
		}

		end_scope();
""", """			statement("spvMesh.set_primitive(spvPI, spvP);");
		}

		end_scope();
		if (mesh_outputs_local)
			end_scope();
"""),
)


def apply(text, edits, name):
    for before, after in edits:
        found = text.count(before)
        if found != 1:
            raise ValueError(f"{name}: expected one place to change, found {found}: {before.strip().splitlines()[0]}")
        text = text.replace(before, after)
    return text


def main(arguments):
    if len(arguments) != 1:
        print("usage: localize_mesh_outputs.py <SPIRV-Cross directory>", file=sys.stderr)
        return 2
    root = Path(arguments[0])
    try:
        changed = {path: apply(path.read_text(encoding="utf-8"), edits, path.name)
                   for path, edits in ((root / "spirv_msl.hpp", HEADER_EDITS), (root / "spirv_msl.cpp", SOURCE_EDITS))}
    except (OSError, ValueError) as error:
        print(error, file=sys.stderr)
        return 1
    for path, text in changed.items():
        path.write_text(text, encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
