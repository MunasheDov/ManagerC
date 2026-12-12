#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#define MARSHAL_INTERNAL
#include "marshal.h"

extern char *marshal_code_gen_type_names[];
extern char *marshal_code_gen_type_strings[];

void marshal_code_gen_acces_pointer_name(FILE *file, boolean root, boolean index, boolean type_hint, boolean get, boolean detailed, boolean create)
{
	fprintf(file, "marshal_pointer");
	if(root)
		fprintf(file, "_root");
	if(index)
		fprintf(file, "_index");
	if(type_hint)
		fprintf(file, "_typed");
	if(get)
		fprintf(file, "_get");
	else
		fprintf(file, "_set");
	if(create)
		fprintf(file, "_create");
	if(detailed)
		fprintf(file, "_detailed");
}

void marshal_code_gen_acces_pointer_func(FILE *file, boolean root, boolean index, boolean type_hint, boolean get, boolean detailed, boolean create, boolean decalaration)
{
	if(root && index)
		return;
	if(get && create)
		return;
	if(detailed && !create)
		return;
	if(decalaration)
		fprintf(file, "extern ");
	if(get)
	{
		if(decalaration)
		{
			fprintf(file, "MarshalAllocationID\t\t");
		}else
			fprintf(file, "MarshalAllocationID ");
	}else 
		fprintf(file, "MarshalAccessReturnCode\t");
	marshal_code_gen_acces_pointer_name(file, root, index, type_hint, get, detailed, create);

	fprintf(file, "(MarshalHandleHeader *h");
	if(!root)
		fprintf(file, ", MarshalAllocationID allocation_id");

	if(index)
		fprintf(file, ", uint32 index");	

	fprintf(file, ", char *name");

	if(!get)
		fprintf(file, ", MarshalAllocationID pointer_id");
	if(type_hint)
		fprintf(file, ", MarshalType pointer_type");

	if(detailed)
		fprintf(file, ", uint32 unit, char *comment");
	if(get)
		fprintf(file, ", MarshalAccessReturnCode *optional_return_code");
	if(decalaration)
	{
		fprintf(file, ");\n");
		return;
	}
	fprintf(file, ")\n{\n");

	if(create)
		fprintf(file, "\tMarshalStructMember member;\n");
	
	if(get)
	{
		fprintf(file, "\tMarshalAccessReturnCode return_code;\n");
		fprintf(file, "\tMarshalAllocationID pointer_id = MARSHAL_ALLOCATION_NULL;\n");
	}	

	if(!type_hint)
	{
		fprintf(file, "\tMarshalTypeID pointer_type = MARSHAL_TYPE_POINTER_NUMBER;\n\tuint32 pointer_indirection;\n");
		if(!get)
		{
			fprintf(file, "\tif(pointer_id != MARSHAL_ALLOCATION_NULL && NULL == marshal_allocation_get(h, pointer_id, NULL, &pointer_type, NULL, NULL))\n");
			fprintf(file, "\t\treturn MARSHAL_ARC_ERROR_INVALID_POINTER;\n");
		}
	}else
	{
		fprintf(file, "#ifdef MARSHAL_DEBUG\n");
		fprintf(file, "\tMarshalTypeID pointer_type_test;\n");
		fprintf(file, "\tif(pointer_id != MARSHAL_ALLOCATION_NULL && NULL != marshal_allocation_get(h, pointer_id, NULL, &pointer_type_test, NULL, NULL))\n\t{\n");
		fprintf(file, "\t\tif(pointer_type != pointer_type_test)\n\t\t{\n");
		
		
		fprintf(file, "\t\t\tprintf(\"Marshal Error: ");
		marshal_code_gen_acces_pointer_name(file, root, index, type_hint, get, detailed, create);
		fprintf(file, " pointer has wrong type\\n\");\n");
		fprintf(file, "\t\t\treturn MARSHAL_ARC_ERROR_INVALID_POINTER;\n");
		fprintf(file, "\t\t}\n\t}\n");
		fprintf(file, "#endif\n");
	}

	if(create)
	{
		if(detailed)
		{
			fprintf(file, "\tmember.unit = unit;\n");
			fprintf(file, "\tmember.comment = comment;\n");
		}else
		{
			fprintf(file, "\tmember.unit = 0;\n");
			fprintf(file, "\tmember.comment = NULL;\n");
		}
		fprintf(file, "\tmember.vector = 1;\n");
		fprintf(file, "\tmember.type = pointer_type;\n");
		fprintf(file, "\tmember.has_range = FALSE;\n");
		fprintf(file, "\tmember.has_default = FALSE;\n");
	}

	if(!get)
		fprintf(file, "\treturn marshal_member_access_pointer(h, name");
	else
		fprintf(file, "\treturn_code = marshal_member_access_pointer(h, name");
	
	//, MarshalAllocationID allocation_id, uint32 index, MarshalType pointer_type, MarshalType pointer_indirection, uint32 *pointer_id, boolean write, MarshalStructMember *create);

	if(root)
		fprintf(file, ", MARSHAL_ALLOCATION_ROOT_ID");
	else
		fprintf(file, ", allocation_id");
	if(index)		
		fprintf(file, ", index");
	else
		fprintf(file, ", 0");
	fprintf(file, ", pointer_type, &pointer_id");

	if(!get)
		fprintf(file, ", TRUE");
	else
		fprintf(file, ", FALSE");
	if(create)
		fprintf(file, ", &member);\n");
	else
		fprintf(file, ", NULL);\n");

	

	if(get)	
	{
		fprintf(file, "\tif(optional_return_code != NULL)\n\t\t*optional_return_code = return_code;\n");
		fprintf(file, "\treturn pointer_id;\n");
	}

	fprintf(file, "}\n\n");
}



void marshal_code_gen_acces_number_func(FILE *file, uint type, boolean root, boolean index, boolean vector, boolean get, boolean detailed, boolean create, boolean decalaration)
{
	if(root && index)
		return;
	if(decalaration)
		fprintf(file, "extern ");
	if(get && !vector)
	{
		if(decalaration)
		{
			if(type == MARSHAL_TYPE_INT8)
				fprintf(file, "%s\t\t\t\t\t\tmarshal_%s", marshal_type_c_names[type], marshal_code_gen_type_strings[type]);
			else
				fprintf(file, "%s\t\t\t\t\tmarshal_%s", marshal_type_c_names[type], marshal_code_gen_type_strings[type]);
		}else
			fprintf(file, "%s marshal_%s", marshal_type_c_names[type], marshal_code_gen_type_strings[type]);
	}else 
		fprintf(file, "MarshalAccessReturnCode\tmarshal_%s", marshal_code_gen_type_strings[type]);
	if(root)
		fprintf(file, "_root");
	if(index)
		fprintf(file, "_index");
	if(vector)
		fprintf(file, "_vector");
	if(get)
		fprintf(file, "_get");
	else
		fprintf(file, "_set");
	if(create)
		fprintf(file, "_create");
	if(detailed)
		fprintf(file, "_detailed");


	fprintf(file, "(MarshalHandleHeader *h");
	if(!root)
		fprintf(file, ", MarshalAllocationID allocation_id");

	if(index)
		fprintf(file, ", uint32 index");	

	fprintf(file, ", char *name");

	if(vector)
		fprintf(file, ", %s *values, uint vector_length", marshal_type_c_names[type]);
	else if(get)
		fprintf(file, ", %s default_return_value", marshal_type_c_names[type]);
	else 
		fprintf(file, ", %s value", marshal_type_c_names[type]);


	if(detailed)
	{
		if(type == MARSHAL_TYPE_BOOLEAN)
			fprintf(file, ", uint32 unit, char *comment, %s *default_value", marshal_type_c_names[type]);
		else if(type >= MARSHAL_TYPE_BOUND_UINT8 && type <= MARSHAL_TYPE_BOUND_UINT8)
			fprintf(file, ", uint32 unit, char *comment, double *min_max_range, %s *default_value", marshal_type_c_names[type]);
		else
			fprintf(file, ", uint32 unit, char *comment, %s *min_max_range, %s *default_value", marshal_type_c_names[type], marshal_type_c_names[type]);
	}
	if(get && !vector)
		fprintf(file, ", MarshalAccessReturnCode *optional_return_code");



	if(decalaration)
	{
		fprintf(file, ");\n");
		return;
	}
	fprintf(file, ")\n{\n");

	fprintf(file, "\tMarshalAccessReturnCode return_code;\n");
	if(create)
	{
		fprintf(file, "\tMarshalStructMember member;\n");
		if(detailed)
		{
			fprintf(file, "\tmember.unit = unit;\n");
			fprintf(file, "\tmember.comment = comment;\n");
			if(type != MARSHAL_TYPE_BOOLEAN)
			{
				fprintf(file, "\tif((member.has_range = (min_max_range != NULL)))\n");
				if(type >= MARSHAL_TYPE_BOUND_UINT8 && type <= MARSHAL_TYPE_BOUND_UINT64)
					fprintf(file, "\t\tmemcpy(member.range.%s_type, min_max_range, sizeof(%s) * 2);\n", marshal_type_names[MARSHAL_TYPE_REAL64], marshal_type_c_names[MARSHAL_TYPE_REAL64]);
				else
					fprintf(file, "\t\tmemcpy(member.range.%s_type, min_max_range, sizeof(%s) * 2);\n", marshal_type_names[type], marshal_type_c_names[type]);
			}else
				fprintf(file, "\tmember.has_range = FALSE;\n");
			fprintf(file, "\tif((member.has_default = (default_value != NULL)))\n");
			if(vector)
				fprintf(file, "\t\tmemcpy(member.default_value.%s_type, default_value, sizeof(%s) * vector_length);\n", marshal_type_names[type], marshal_type_c_names[type]);
			else
				fprintf(file, "\t\tmember.default_value.%s_type[0] = *default_value;\n", marshal_type_names[type]);
		}else
		{
			fprintf(file, "\tmember.unit = 0;\n");
			fprintf(file, "\tmember.comment = NULL;\n");
			fprintf(file, "\tmember.has_range = FALSE;\n");
			fprintf(file, "\tmember.has_default = FALSE;\n");
		}
	}
	fprintf(file, "\treturn_code = marshal_member_access_number(h, name");
	if(root)
		fprintf(file, ", MARSHAL_ALLOCATION_ROOT_ID");
	else
		fprintf(file, ", allocation_id");
	if(index)		
		fprintf(file, ", index");
	else
		fprintf(file, ", 0");
	fprintf(file, ", %u", type);
	if(vector)
		fprintf(file, ", vector_length, values");
	else if(get)
		fprintf(file, ", 1, &default_return_value");
	else
		fprintf(file, ", 1, &value");

	if(get)
		fprintf(file, ", FALSE");
	else
		fprintf(file, ", TRUE");
	if(create)
		fprintf(file, ", &member");
	else
		fprintf(file, ", NULL");
	fprintf(file, ");\n");

	if(get && !vector)
	{
		fprintf(file, "\tif(optional_return_code != NULL)\n\t\t*optional_return_code = return_code;\n");
		fprintf(file, "\treturn default_return_value;\n");
	}else
		fprintf(file, "\treturn return_code;\n");
	
	fprintf(file, "}\n\n");
}

void marshal_code_gen_acces_text_func(FILE *file, boolean root, boolean index, boolean buffer, boolean get, boolean detailed, boolean create, boolean decalaration)
{
	if(root && index)
		return;
	if(buffer && !get)
		return;
	if(detailed && !create)
		return;
	if(decalaration)
		fprintf(file, "extern ");
	if(get)
	{
		if(decalaration)
			fprintf(file, "char\t\t\t\t\t\t*marshal_text");
		else
			fprintf(file, "char *marshal_text");
	}else 
		fprintf(file, "MarshalAccessReturnCode\tmarshal_text");
	if(root)
		fprintf(file, "_root");
	if(index)
		fprintf(file, "_index");
	if(get)
		fprintf(file, "_get");
	else
		fprintf(file, "_set");
	if(create)
		fprintf(file, "_create");
	if(detailed)
		fprintf(file, "_detailed");
	if(buffer)
		fprintf(file, "_buffer");

	fprintf(file, "(MarshalHandleHeader *h");

	if(!root)
		fprintf(file, ", MarshalAllocationID allocation_id");

	if(index)
		fprintf(file, ", uint32 index");	

	fprintf(file, ", char *name");

	if(get)
	{
		fprintf(file, ", char *default_text");
	}else 
		fprintf(file, ", char *text");

	if(buffer)
		fprintf(file, ", char string_buffer[64]");



	if(detailed)
		fprintf(file, ", uint32 unit, uint32 buffer_size, char *comment, char *default_text_string, boolean pointer");
	if(get)
		fprintf(file, ", MarshalAccessReturnCode *optional_return_code");


	if(decalaration)
	{
		fprintf(file, ");\n");
		return;
	}
	fprintf(file, ")\n{\n");
	if(get)
	{
		fprintf(file, "\tMarshalAccessReturnCode return_code = 0;\n");
		if(get && !create)
			fprintf(file, "\tchar *text = NULL;\n");

		fprintf(file, "\treturn_code = marshal_member_access_read_text(h, name");
		if(root)
			fprintf(file, ", MARSHAL_ALLOCATION_ROOT_ID");
		else
			fprintf(file, ", allocation_id");
		if(index)
			fprintf(file, ", index");
		else
			fprintf(file, ", 0");

		if(create)
			fprintf(file, ", &default_text");
		else
			fprintf(file, ", &text");
		if(buffer)
			fprintf(file, ", string_buffer);\n");
		else
			fprintf(file, ", NULL);\n");
		if(create)
		{
			fprintf(file, "\tif(return_code == MARSHAL_ARC_ERROR_NO_SUCH_STRUCT_MEMBER)\n\t{\n");

			fprintf(file, "\t\tMarshalStructMember create;\n");

			if(detailed)
			{
				fprintf(file, "\t\tcreate.unit = unit;\n");
				fprintf(file, "\t\tcreate.comment = comment;\n");
				fprintf(file, "\t\tcreate.has_range = FALSE;\n");
				fprintf(file, "\t\tcreate.vector = 1;\n");
				fprintf(file, "\t\tif(pointer)\n");
				fprintf(file, "\t\t\tcreate.type = MARSHAL_TYPE_POINTER_TEXT;\n");
				fprintf(file, "\t\telse\n");
				fprintf(file, "\t\t{\n");

				fprintf(file, "\t\t\tcreate.type = MARSHAL_TYPE_TEXT;\n");
				fprintf(file, "\t\t\tcreate.vector = buffer_size;\n");

				fprintf(file, "\t\t\tif((create.has_default = (default_text_string != NULL)))\n");
				fprintf(file, "\t\t\t{\n");
				fprintf(file, "\t\t\t\tuint i;\n");
				fprintf(file, "\t\t\t\tfor(i = 0; i < 256 - 1 && i < buffer_size - 1 && default_text_string[i] != 0; i++);\n");
				fprintf(file, "\t\t\t\tmemcpy(create.default_value.text_string, default_text_string, i);\n");
				fprintf(file, "\t\t\t\tmemset(&create.default_value.text_string[i], 0, buffer_size - i);\n");
				fprintf(file, "\t\t\t}\n");
				fprintf(file, "\t\t}\n");
			}else
			{
				fprintf(file, "\t\tcreate.unit = 0;\n");
				fprintf(file, "\t\tcreate.comment = NULL;\n");
				fprintf(file, "\t\tcreate.vector = 1;\n");
				fprintf(file, "\t\tcreate.type = MARSHAL_TYPE_TEXT;\n");
				fprintf(file, "\t\tcreate.has_default = FALSE;\n");
				fprintf(file, "\t\tcreate.has_range = FALSE;\n");
			}
			fprintf(file, "\t\treturn_code = marshal_member_access_write_text(h, name");
			if(root)
				fprintf(file, ", MARSHAL_ALLOCATION_ROOT_ID");
			else
				fprintf(file, ", allocation_id");
			if(index)
				fprintf(file, ", index");
			else
				fprintf(file, ", 0");

			fprintf(file, ", default_text, &create);\n");
			fprintf(file, "\t}\n");
		}
		fprintf(file, "\tif(optional_return_code != NULL)\n\t\t*optional_return_code = return_code;\n");
		if(create)
			fprintf(file, "\treturn default_text;\n");
		else
		{
			fprintf(file, "\tif(return_code != MARSHAL_ARC_SUCCESS)\n");
			fprintf(file, "\t\treturn default_text;\n");
			fprintf(file, "\treturn text;\n");
		}
	}else
	{

		if(create)
		{
			fprintf(file, "\tMarshalStructMember create;\n");
			if(detailed)
			{
				fprintf(file, "\tcreate.unit = unit;\n");
				fprintf(file, "\tcreate.comment = comment;\n");
				fprintf(file, "\tif(pointer)\n");
				fprintf(file, "\t{\n");
				fprintf(file, "\t\tcreate.type = MARSHAL_TYPE_POINTER_TEXT;\n");
				fprintf(file, "\t\tcreate.vector = 1;\n");
				fprintf(file, "\t}else\n");
				fprintf(file, "\t{\n");
				fprintf(file, "\t\tcreate.type = MARSHAL_TYPE_TEXT;\n");
				fprintf(file, "\t\tcreate.vector = buffer_size;\n");
				fprintf(file, "\t}\n");
				fprintf(file, "\tcreate.has_range = FALSE;\n");
				fprintf(file, "\tif(create.has_default = (!pointer && default_text_string != NULL))\n");
				fprintf(file, "\t{\n");
				fprintf(file, "\t\tuint i;\n");
				fprintf(file, "\t\tfor(i = 0; i < 256 - 1 && i < buffer_size - 1 && default_text_string[i] != 0; i++);\n");
				fprintf(file, "\t\tmemcpy(create.default_value.text_string, default_text_string, i);\n");
				fprintf(file, "\t\tmemset(&create.default_value.text_string[i], 0, buffer_size - i);\n");
				fprintf(file, "\t}\n");
			}else
			{
				fprintf(file, "\tcreate.unit = 0;\n");
				fprintf(file, "\tcreate.comment = NULL;\n");
				fprintf(file, "\tcreate.vector = 1;\n");
				fprintf(file, "\tcreate.type = MARSHAL_TYPE_TEXT;\n");
				fprintf(file, "\tcreate.has_default = FALSE;\n");
				fprintf(file, "\tcreate.has_range = FALSE;\n");
			}
		}
		fprintf(file, "\treturn marshal_member_access_write_text(h, name");
		if(root)
			fprintf(file, ", MARSHAL_ALLOCATION_ROOT_ID");
		else
			fprintf(file, ", allocation_id");
		if(index)
			fprintf(file, ", index");
		else
			fprintf(file, ", 0");

		if(create)
			fprintf(file, ", text, &create);\n");
		else
			fprintf(file, ", text, NULL);\n");
	}

	fprintf(file, "}\n\n");
}


void marshal_code_gen_acces_enum_func(FILE *file, boolean root, boolean index, boolean get, boolean detailed, boolean create, boolean decalaration)
{
	if(root && index)
		return;
	if(detailed && !create)
		return;
	if(decalaration)
		fprintf(file, "extern ");
	if(get)
	{
		if(decalaration)
			fprintf(file, "uint8\t\t\t\t\tmarshal_enum_slot");
		else
			fprintf(file, "uint8 marshal_enum_slot");
	} else
		fprintf(file, "MarshalAccessReturnCode\tmarshal_enum_slot");
	if(root)
		fprintf(file, "_root");
	if(index)
		fprintf(file, "_index");
	if(get)
		fprintf(file, "_get");
	else
		fprintf(file, "_set");
	if(create)
		fprintf(file, "_create");
	if(detailed)
		fprintf(file, "_detailed");

	fprintf(file, "(MarshalHandleHeader *h");

	if(!root)
		fprintf(file, ", MarshalAllocationID allocation_id");

	if(index)
		fprintf(file, ", uint32 index");

	fprintf(file, ", char *name");

	if(!get)
		fprintf(file, ", uint8 slot");

	if(create)
		fprintf(file, ", MarshalTypeID type");

	if(detailed)
		fprintf(file, ", uint32 unit, char *comment, uint8 default_slot");
	if(get)
		fprintf(file, ", MarshalAccessReturnCode *optional_return_code");


	if(decalaration)
	{
		fprintf(file, ");\n");
		return;
	}
	fprintf(file, ")\n{\n");

//	marshal_member_access_enum_slot(MarshalHandleHeader * h, char *member_name, MarshalAllocationID allocation_id, uint32 index, MarshalType type, uint8 * value, boolean write, MarshalStructMember * create);

	if(get)
	{
		fprintf(file, "\tMarshalAccessReturnCode return_code = 0;\n");
		if(get)
			fprintf(file, "\tuint8 slot = 0;\n");

		fprintf(file, "\treturn_code = marshal_member_access_enum_slot(h, name");
		if(root)
			fprintf(file, ", MARSHAL_ALLOCATION_ROOT_ID");
		else
			fprintf(file, ", allocation_id");
		if(index)
			fprintf(file, ", index");
		else
			fprintf(file, ", 0");

		if(create)
			fprintf(file, ", type");
		else
			fprintf(file, ", 0");
		fprintf(file, ", &slot, FALSE, NULL);\n");
		if(create)
		{
			fprintf(file, "\tif(return_code == MARSHAL_ARC_ERROR_NO_SUCH_STRUCT_MEMBER)\n\t{\n");

			fprintf(file, "\t\tMarshalStructMember create;\n");

			if(detailed)
			{
				fprintf(file, "\t\tcreate.unit = unit;\n");
				fprintf(file, "\t\tcreate.comment = comment;\n");
				fprintf(file, "\t\t;\n");
				fprintf(file, "\t\t;\n");
				fprintf(file, "\t\tcreate.vector = 1;\n");
				fprintf(file, "\t\tcreate.type = type;\n");

			}else
			{
				fprintf(file, "\t\tcreate.unit = 0;\n");
				fprintf(file, "\t\tcreate.comment = NULL;\n");
				fprintf(file, "\t\tcreate.has_default = FALSE;\n");
				fprintf(file, "\t\tcreate.has_range = FALSE;\n");
				fprintf(file, "\t\tcreate.vector = 1;\n");
				fprintf(file, "\t\tcreate.type = type;\n");
			}
			fprintf(file, "\t\treturn_code = marshal_member_access_enum_slot(h, name");
			if(root)
				fprintf(file, ", MARSHAL_ALLOCATION_ROOT_ID");
			else
				fprintf(file, ", allocation_id");
			if(index)
				fprintf(file, ", index");
			else
				fprintf(file, ", 0");

			fprintf(file, ", type, &slot, FALSE, &create);\n");
			fprintf(file, "\t}\n");
		}
		fprintf(file, "\tif(optional_return_code != NULL)\n\t\t*optional_return_code = return_code;\n");		
		fprintf(file, "\treturn slot;\n");
	} else
	{

		if(create)
		{
			fprintf(file, "\tMarshalStructMember create;\n");
			if(detailed)
			{
				fprintf(file, "\tcreate.unit = unit;\n");
				fprintf(file, "\tcreate.comment = comment;\n");
				fprintf(file, "\tif(create.has_default = (default_slot != 0))\n");
				fprintf(file, "\t\tcreate.default_value.uint8_type[0] = default_slot;\n");
				fprintf(file, "\tcreate.has_range;\n");
				fprintf(file, "\tcreate.vector = 1;\n");
				fprintf(file, "\tcreate.type = type;\n");
			} else
			{
				fprintf(file, "\tcreate.unit = 0;\n");
				fprintf(file, "\tcreate.comment = NULL;\n");
				fprintf(file, "\t;\n");
				fprintf(file, "\t;\n");
				fprintf(file, "\tcreate.vector = 1;\n");
				fprintf(file, "\tcreate.type = type;\n");
			}
		}
		fprintf(file, "\treturn marshal_member_access_enum_slot(h, name");
		if(root)
			fprintf(file, ", MARSHAL_ALLOCATION_ROOT_ID");
		else
			fprintf(file, ", allocation_id");
		if(index)
			fprintf(file, ", index");
		else
			fprintf(file, ", 0");

		if(create)
			fprintf(file, ", type, &slot, TRUE, &create);\n");
		else
			fprintf(file, ", 0, &slot, TRUE, NULL);\n");
	}


	fprintf(file, "}\n\n");
}

void marshal_code_gen_access()
{
	FILE *file;
	uint i, j, k, decalaration;

	file = stdout;
	for(decalaration = 0; decalaration < 2; decalaration++)
	{
		if(decalaration)
			file = fopen("C:/Mergesource/marshal_generated_access_api.h", "w");
		else
			file = fopen("C:/Mergesource/marshal_generated_access_api.c", "w");
		fprintf(file, "#include <string.h>\n");
		fprintf(file, "#include \"forge.h\"\n");
		fprintf(file, "#define MARSHAL_INTERNAL\n");
		fprintf(file, "#include \"marshal.h\"\n");
		fprintf(file, "/* Code generated by marshal_code_gen_access.c. Do not hand edit. */\n\n");

		for(j = 0; j < 64; j++)
			marshal_code_gen_acces_pointer_func(file, !(j & 32), (j & 16), (j & 8), (j & 4), j & 2, j & 1, decalaration);
		if(decalaration)
			fprintf(file, "\n");


		for(j = 0; j < 64; j++)
			marshal_code_gen_acces_text_func(file, !(j & 32), (j & 16), (j & 8), (j & 4), j & 2, j & 1, decalaration);
		if(decalaration)
			fprintf(file, "\n");

		for(j = 0; j < 32; j++)
			marshal_code_gen_acces_enum_func(file, (j & 16), (j & 8), (j & 4), j & 2, j & 1, decalaration);
		if(decalaration)
			fprintf(file, "\n");


		for(i = 0; i < MARSHAL_TYPE_END_OF_NUMBERS; i++)
		{
			for(j = 0; j < 8; j++)
			{
				marshal_code_gen_acces_number_func(file, i, !(j & 4), j & 2, j & 1, 0, FALSE, FALSE, decalaration);
				marshal_code_gen_acces_number_func(file, i, !(j & 4), j & 2, j & 1, 1, FALSE, FALSE, decalaration);
				marshal_code_gen_acces_number_func(file, i, !(j & 4), j & 2, j & 1, 0, FALSE, TRUE, decalaration);
				marshal_code_gen_acces_number_func(file, i, !(j & 4), j & 2, j & 1, 1, FALSE, TRUE, decalaration);
				marshal_code_gen_acces_number_func(file, i, !(j & 4), j & 2, j & 1, 0, TRUE, TRUE, decalaration);
				marshal_code_gen_acces_number_func(file, i, !(j & 4), j & 2, j & 1, 1, TRUE, TRUE, decalaration);
			}
			if(decalaration)
				fprintf(file, "\n");
		}
		fprintf(file, "\n");

		if(file != stdout)
			fclose(file);
	}
}

