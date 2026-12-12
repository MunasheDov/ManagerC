#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#define MARSHAL_INTERNAL
#include "marshal.h"

extern char *marshal_code_gen_type_names[];
extern char *marshal_code_gen_type_strings[];


typedef enum{
	MARSHAL_CTPT_NUMBER,
	MARSHAL_CTPT_COUNTER,
	MARSHAL_CTPT_TYPE,
	MARSHAL_CTPT_ENUM,
	MARSHAL_CTPT_VOID,
	MARSHAL_CTPT_COMPOUND,
	MARSHAL_CTPT_TEXT
}MarshalCodeTestParamType;

typedef struct{
	MarshalCodeTestParamType type;
	MarshalTypeID data_type;
	uint vector;
	boolean indirection;
	boolean dependent;
	uint id;
	uint value;
}MarshalCodeTestParam;

char *marshal_code_gen_test_param_names[] = {"alpha",
											"bravo",
											"charly",
											"delta",
											"echo",
											"foxtrot",
											"golf",
											"hotel",
											"india",
											"juliet",
											"kilo",
											"lima",
											"mike",
											"november",
											"oskar",
											"papa",
											"qubec",
											"romeo",
											"sierra",
											"tango",
											"uniform",
											"victor",
											"wiskey",
											"xray",
											"yankee",
											"zulu"};

#define MARSHAL_CODE_GEN_TEST_PARAM_NAME_COUNT 26


float marshal_code_gen_randf(uint32 index)
{
	index = (index << 13) ^ index;
	return (((index * (index * index * 15731 + 789221) + 1376312589) & 0x7fffffff) / 1073741824.0f) * 0.5f;
}
uint marshal_code_gen_randi(uint32 index)
{
	index = (index << 13) ^ index;
	index = ((index * (index * index * 15731 + 789221) + 1376312589) & 0x7fffffff);
	return (index >> 4) ^ (index << 1);
}


void marshal_code_gen_test_generate_struct(FILE *file, MarshalCodeTestParam *params, uint param_count, uint division, boolean string, boolean is_union, char *name, char *postfix)
{
	uint i;
	char *compund_type = "struct";
	if(is_union)
		compund_type = "union";
	if(string)
		fprintf(file, "\t\t\t\"%s{\\n\"\n", compund_type);
	else
		fprintf(file, "\t\ttypedef %s{\n", compund_type);
	for(i = 0; i < param_count; i++)
	{
		if(i == division)
		{
			if(string)
			{
				fprintf(file, "\t\t\t\"}MyCompound%s;\\n\"\n", postfix);
				fprintf(file, "\t\t\t\"struct{\\n\"\n");
			}else
			{
				fprintf(file, "\t\t}MyCompound%s;\n", postfix);
				fprintf(file, "\t\tstruct{\n");
			}
			is_union = FALSE;
		}
		fprintf(file, "\t\t\t");
		if(string)
			fprintf(file, "\"");
		if(MARSHAL_TYPE_IS_ENUM(params[i].data_type))
		{
			if(string)
			{
				if(MARSHAL_TYPE_IS_ENUM_UNORDERD(params[i].data_type))
					fprintf(file, "\tEnumUnOrdered%s ", marshal_code_gen_test_param_names[(params[i].data_type - MARSHAL_TYPE_CUSTOM_ID_START) / MARSHAL_TYPE_CUSTOM_ID_GAP]);
				else
					fprintf(file, "\tEnumOrdered%s ", marshal_code_gen_test_param_names[(params[i].data_type - MARSHAL_TYPE_CUSTOM_ID_START) / MARSHAL_TYPE_CUSTOM_ID_GAP]);
			}else
				fprintf(file, "\tint ");
		}else if(MARSHAL_TYPE_IS_STRUCT(params[i].data_type) || MARSHAL_TYPE_IS_UNION(params[i].data_type))
			fprintf(file, "\tMyCompound%s ", postfix);
		else if(params[i].data_type < MARSHAL_TYPE_END_OF_KNOWN)
			fprintf(file, "\t%s ", marshal_type_c_names[params[i].data_type]);
		else
			fprintf(file, "\tError Type ");

		if(params[i].indirection)
		{
			if(params[i].data_type != MARSHAL_TYPE_POINTER_NUMBER && params[i].data_type != MARSHAL_TYPE_POINTER_TEXT)
				fprintf(file, "*");
			if(params[i].dependent && string)
				fprintf(file, "[%s_count]", marshal_code_gen_test_param_names[params[i].id]);
		}
		fprintf(file, "%s", marshal_code_gen_test_param_names[params[i].id]);
		if(params[i].type == MARSHAL_CTPT_COUNTER)
			fprintf(file, "_count");
		if(params[i].type == MARSHAL_CTPT_TYPE)
			fprintf(file, "_type");
		if(!params[i].indirection && params[i].vector > 1)
			fprintf(file, "[%u]", params[i].vector);
		if(string && is_union)
			fprintf(file, " : %u", i);
		if(string)
			fprintf(file, ";\\n\"");
		else
			fprintf(file, ";");
		if(i + 1 < param_count)
			fprintf(file, "\n");
	}
	if(string)
		fprintf(file, "\n\t\t\t\"}%s;\\n\";\n", name);
	else
		fprintf(file, "\n\t\t\t\tuint64 magic_number;/* testing do buffer overrun */\n\t\t}%s;\n", name);
}
#define MARSHAL_TEST_ENUM_SIZE 8

void marshal_code_gen_test_generate_enum(FILE *file, MarshalTypeID type, uint value)
{
	char buffer[16];
	uint i, j;
	fprintf(file, "\t\t\t\"enum{\\n\"\n");
	for(i = 0; i < 8; i++)
	{
		for(j = 0; marshal_code_gen_test_param_names[(i + value) % MARSHAL_TEST_ENUM_SIZE][j] != 0; j++)
			buffer[j] = marshal_code_gen_test_param_names[(i + value) % MARSHAL_TEST_ENUM_SIZE][j] + 'A' - 'a';
		buffer[j] = 0;
		fprintf(file, "\t\t\t\"\t%s", buffer);
		if(MARSHAL_TYPE_IS_ENUM_UNORDERD(type))
			fprintf(file, " = %u", value + ((value % 5 + 1)) * i);
		fprintf(file, ",\\n\"\n");
	}
	if(MARSHAL_TYPE_IS_ENUM_UNORDERD(type))
		fprintf(file, "\t\t\t\"}EnumUnOrdered%s;\\n\"\n", marshal_code_gen_test_param_names[(type - MARSHAL_TYPE_CUSTOM_ID_START) / MARSHAL_TYPE_CUSTOM_ID_GAP]);
	else
		fprintf(file, "\t\t\t\"}EnumOrdered%s;\\n\"\n", marshal_code_gen_test_param_names[(type - MARSHAL_TYPE_CUSTOM_ID_START) / MARSHAL_TYPE_CUSTOM_ID_GAP]);
}

void marshal_code_gen_test_generate_test_initialization(FILE *file, MarshalCodeTestParam *from_params, uint from_param_count, uint from_division, char *target, boolean from_memory)
{
	char *boolean_text[2] = {"FALSE", "TRUE"}, charcter[2] = {'\0', '\0'}, buffer_a[32], buffer_b[32];
	uint i, j;
	if(target == NULL)
	{
		if(from_memory)
			target = "read_memory.";
		else
			target = "MARSHAL_ALLOCATION_ROOT_ID";
	}
	for(i = from_division; i < from_param_count; i++)
	{
		if(from_memory)
		{
			if(from_params[i].type == MARSHAL_CTPT_COUNTER)
			{
				fprintf(file, "\t\t\t%s%s_count = %u;\n", target, marshal_code_gen_test_param_names[from_params[i].id], from_params[i].value);
			}else if(from_params[i].type == MARSHAL_CTPT_TYPE)
			{
				fprintf(file, "\t\t\t%s%s_type = %u;\n", target, marshal_code_gen_test_param_names[from_params[i].id], from_params[i].value);
			}else if((from_params[i].type == MARSHAL_CTPT_NUMBER ||
				   from_params[i].type == MARSHAL_CTPT_ENUM) && !from_params[i].indirection)
			{
				if(from_params[i].vector > 1)
				{
					fprintf(file, "\t\t\tfor(i = 0; i < %u; i++)\n", from_params[i].vector);
					fprintf(file, "\t\t\t\t%s%s[i] = %u;\n", target, marshal_code_gen_test_param_names[from_params[i].id], from_params[i].value);
				}else
					fprintf(file, "\t\t\t%s%s = %u;\n", target, marshal_code_gen_test_param_names[from_params[i].id], from_params[i].value);
			}else if(from_params[i].type == MARSHAL_CTPT_TEXT)
			{
				if(from_params[i].indirection)
					fprintf(file, "\t\t\t%s%s = \"%s\";\n", target, marshal_code_gen_test_param_names[from_params[i].id], marshal_code_gen_test_param_names[from_params[i].value]);
				else
				{
					fprintf(file, "\t\t\tsprintf(%s%s, \"", target, marshal_code_gen_test_param_names[from_params[i].id]);
					for(j = 0; marshal_code_gen_test_param_names[from_params[i].value][j] != 0 && j < from_params[i].vector - 1; j++)
					{
						charcter[0] = marshal_code_gen_test_param_names[from_params[i].value][j];
						fprintf(file, "%s", charcter);
					}
					fprintf(file, "\");\n");
				}
			}else if(from_params[i].type == MARSHAL_CTPT_COMPOUND)
			{
				if(from_params[i].indirection)
				{
					fprintf(file, "\t\t\t%s%s = %s_buffer;\n", target, marshal_code_gen_test_param_names[from_params[i].id], marshal_code_gen_test_param_names[from_params[i].id]);
					sprintf(buffer_a, "%s_buffer", marshal_code_gen_test_param_names[from_params[i].id]);

				}else
					sprintf(buffer_a, "%s%s", target, marshal_code_gen_test_param_names[from_params[i].id]);
				if(MARSHAL_TYPE_IS_UNION(from_params[i].data_type))
				{
					for(j = 0; from_params[j].type != MARSHAL_CTPT_TYPE; j++);	
					sprintf(buffer_b, "%s.", buffer_a);
					j = from_params[j].value;
					marshal_code_gen_test_generate_test_initialization(file, &from_params[j], 1, 0, buffer_b, from_memory);
				}else
				{
					for(j = 0; j < from_params[i].vector || j < 1; j++)
					{
						if(from_params[i].indirection || from_params[i].vector)
							sprintf(buffer_b, "%s[%u].", buffer_a, j);
						else
							sprintf(buffer_b, "%s.", buffer_a, j);
						marshal_code_gen_test_generate_test_initialization(file, from_params, from_division, 0, buffer_b, from_memory);
					}
				}				
			}else
				fprintf(file, "\t\t\t%s%s = %s_buffer;\n", target, marshal_code_gen_test_param_names[from_params[i].id], marshal_code_gen_test_param_names[from_params[i].id]);


		}else
		{
			if(from_params[i].type == MARSHAL_CTPT_NUMBER)
			{
				if(from_params[i].vector)
					fprintf(file, "\t\t\tif(MARSHAL_ARC_SUCCESS != (return_code = marshal_%s_vector_set(from, %s, \"%s\", %s_array, %u)))\n", marshal_code_gen_type_strings[from_params[i].data_type], target, marshal_code_gen_test_param_names[from_params[i].id], marshal_code_gen_test_param_names[from_params[i].id], from_params[i].vector);
				else
					fprintf(file, "\t\t\tif(MARSHAL_ARC_SUCCESS != (return_code = marshal_%s_set(from, %s, \"%s\", %u)))\n", marshal_code_gen_type_strings[from_params[i].data_type], target, marshal_code_gen_test_param_names[from_params[i].id], from_params[i].value);
				fprintf(file, "\t\t\t\tprintf(\"Error initializing value %s with return code %%u\\n\", return_code);\n", marshal_code_gen_test_param_names[from_params[i].id]);

			}else if(from_params[i].type == MARSHAL_CTPT_TEXT)
			{
				fprintf(file, "\t\t\tif(MARSHAL_ARC_SUCCESS != (return_code = marshal_text_set(from, %s, \"%s\", \"%s\")))\n", target, marshal_code_gen_test_param_names[from_params[i].id], marshal_code_gen_test_param_names[from_params[i].value]);
				fprintf(file, "\t\t\t\tprintf(\"Error initializing value %s with return code %%u\\n\", return_code);\n", marshal_code_gen_test_param_names[from_params[i].id]);
			}
			else if(from_params[i].type == MARSHAL_CTPT_ENUM)
			{

				fprintf(file, "\t\t\tif(MARSHAL_ARC_SUCCESS != (return_code = marshal_member_access_enum_slot(from, %s, \"%s\", 0, 0, &slot, TRUE, NULL)))\n", target, marshal_code_gen_test_param_names[from_params[i].id]);
				fprintf(file, "\t\t\t\tprintf(\"Error initializing value %s with return code %%u\\n\", return_code);\n", marshal_code_gen_test_param_names[from_params[i].id]);
			}
			else if(from_params[i].type == MARSHAL_CTPT_COMPOUND)
			{
				MarshalAllocationID *allocation_id;
				if(from_params[i].vector > 1)
					fprintf(file, "\t\t\tmarshal_allocation_allocate(from, %u, MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_GAP, &allocation_id, NULL, 0, TRUE);\n", from_params[i].vector);
				else
					fprintf(file, "\t\t\tmarshal_allocation_allocate(from, 1, MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_GAP, &allocation_id, NULL, 0, TRUE);\n");
				fprintf(file, "\t\t\tif(MARSHAL_ARC_SUCCESS != (return_code = marshal_pointer_set(from, %s, \"%s\", allocation_id)))\n", target, marshal_code_gen_test_param_names[from_params[i].id]);
				fprintf(file, "\t\t\t\tprintf(\"Error initializing value %s with return code %%u\\n\", return_code);\n", marshal_code_gen_test_param_names[from_params[i].id]);
				marshal_code_gen_test_generate_test_initialization(file, from_params, from_division, 0, "allocation_id", from_memory);
			}
		}
	}
}

void marshal_code_gen_test_generate_test(FILE *file,
										 MarshalCodeTestParam *from_params, uint from_param_count, uint from_division, boolean from_memory, 
										 MarshalCodeTestParam *to_params, uint to_param_count, uint to_division, boolean to_memory, uint test_id, boolean print)
{
	char *boolean_text[2] = {"FALSE", "TRUE"}, charcter[2] = {'\0', '\0'};
	uint64 magic_number = 1976122720210606000;
	uint i, j, vector;
	boolean test, from_is_union = FALSE, to_is_union = FALSE;
	from_memory = !!from_memory;
	to_memory = !!to_memory;
	if(from_memory)
	{
		for(i = 0; i < from_param_count && !MARSHAL_TYPE_IS_UNION(from_params[i].data_type); i++);
		if(i < from_param_count)
			from_is_union = TRUE;
	}
	if(to_memory)
	{
		for(i = 0; i < to_param_count && !MARSHAL_TYPE_IS_UNION(to_params[i].data_type); i++);
		if(i < to_param_count)
			to_is_union = TRUE;
	}

	fprintf(file, "\t{\n");
	
	fprintf(file, "\t\tMarshalHandleHeader *from;\n");
	fprintf(file, "\t\tMarshalHandleHeader *to;\n");
	if(!from_memory)
	{
		for(i = 0; i < from_param_count; i++)
		{
			if(from_params[i].type == MARSHAL_CTPT_NUMBER && from_params[i].vector > 1)
			{
				fprintf(file, "\t\t%s %s_array[%u] = {%u", marshal_type_c_names[from_params[i].data_type], marshal_code_gen_test_param_names[from_params[i].id], from_params[i].vector, from_params[i].value);
				for(j = 1; j < from_params[i].vector; j++)
					fprintf(file, ", %u", from_params[i].value + j);
				fprintf(file, "};\n");
			}
		}
	}
	fprintf(file, "\t\tchar *from_struct =\n");
	for(i = 0; i < from_param_count; i++)
		if(from_params[i].type == MARSHAL_CTPT_ENUM)
			marshal_code_gen_test_generate_enum(file, from_params[i].data_type, from_params[i].value);
	marshal_code_gen_test_generate_struct(file, from_params, from_param_count, from_division, TRUE, from_is_union, "root", "In");
	fprintf(file, ";\n\t\tchar *to_struct =\n");
	for(i = 0; i < to_param_count; i++)
		if(to_params[i].type == MARSHAL_CTPT_ENUM)
			marshal_code_gen_test_generate_enum(file, to_params[i].data_type, to_params[i].value);
	marshal_code_gen_test_generate_struct(file, to_params, to_param_count, to_division, TRUE, to_is_union, "root", "Out");
	fprintf(file, ";\n\n");

	if(from_memory)
		marshal_code_gen_test_generate_struct(file, from_params, from_param_count, from_division, FALSE, from_is_union, "read_memory", "In");
	if(to_memory)
		marshal_code_gen_test_generate_struct(file, to_params, to_param_count, to_division, FALSE, to_is_union, "write_memory", "Out");

	if(from_memory)
	{
		for(i = 0; i < from_param_count; i++)
		{
			if(from_params[i].type != MARSHAL_CTPT_TEXT && from_params[i].indirection)
			{
				if(MARSHAL_TYPE_IS_STRUCT(from_params[i].data_type) || MARSHAL_TYPE_IS_UNION(from_params[i].data_type))
					fprintf(file, "\t\tMyCompoundIn %s_buffer",marshal_code_gen_test_param_names[from_params[i].id]);
				else if(MARSHAL_TYPE_IS_ENUM(from_params[i].data_type))
					fprintf(file, "\t\tint %s_buffer", marshal_code_gen_test_param_names[from_params[i].id]);
				else if(from_params[i].data_type < MARSHAL_TYPE_END_OF_KNOWN)
				{
					fprintf(file, "\t\t%s %s_buffer", marshal_type_c_names[from_params[i].data_type], marshal_code_gen_test_param_names[from_params[i].id]);
				}
				if(from_params[i].vector)
					fprintf(file, "[%u]", from_params[i].vector);
				else
					fprintf(file, "[1]");

				if(!MARSHAL_TYPE_IS_STRUCT(from_params[i].data_type) && !MARSHAL_TYPE_IS_UNION(from_params[i].data_type))
				{
					fprintf(file, " = {%u", from_params[i].value);
					for(j = 1; j < from_params[i].vector; j++)
						fprintf(file, ", %u", from_params[i].value);
					fprintf(file, "};\n");
				}else
					fprintf(file, ";\n");
			}
		}
	}



	fprintf(file, "\t\tMarshalAllocationID allocation_id;\n");
	fprintf(file, "\t\tMarshalInstructionCache *cache;\n");
	if(!from_memory || !to_memory)
		fprintf(file, "\t\tMarshalAccessReturnCode return_code;\n");
	fprintf(file, "\t\tchar *string, *string2, string_buffer[64];\n\n");
	fprintf(file, "\t\tuint8 slot = 2;\n");
	fprintf(file, "\t\tuint i;\n\n");

	if(print)
	{
		fprintf(file, "\t\t\t/* print structures */\n\n");
		fprintf(file, "\t\tprintf(\"%%s\\n\", from_struct);\n");
		fprintf(file, "\t\tprintf(\"%%s\\n\", to_struct);\n");
	}

	fprintf(file, "\t\t\t/* set up marshal data structures */\n\n");
	fprintf(file, "\t\tfrom = marshal_parser_from_c_code(from_struct, 0, %s);\n", boolean_text[from_memory]);
	fprintf(file, "\t\tto = marshal_parser_from_c_code(to_struct, 0, %s);\n", boolean_text[to_memory]);
	fprintf(file, "\t\tcache = marshal_transform_create(from, to, %s, %s);\n\n", boolean_text[from_memory], boolean_text[to_memory]);
	
	fprintf(file, "\t\tif(cache != NULL)\n\t\t{\n");
	fprintf(file, "\t\t\t/* initialize data */\n\n");
	

	marshal_code_gen_test_generate_test_initialization(file, from_params, from_param_count, from_division, NULL, from_memory);


	fprintf(file, "\n\t\t\t/* transform the memory */\n\n");

	if(to_memory)
	{
		fprintf(file, "\n\t\t\tmemset(&write_memory, 0, sizeof write_memory);\n");
		fprintf(file, "\t\t\twrite_memory.magic_number = %llu;\n\n", magic_number);
	}

	

	fprintf(file, "\t\t\tmarshal_transform(cache, from, to, ");
	if(from_memory)
		fprintf(file, "(uint8 *)&read_memory, ");
	else
		fprintf(file, "NULL, ");
	if(to_memory)
		fprintf(file, "(uint8 *)&write_memory);\n\n");
	else
		fprintf(file, "NULL);\n\n");


	fprintf(file, "\t\t\t/* test */\n\n");

	if(to_memory)
	{
		fprintf(file, "\t\t\tif(write_memory.magic_number != %llu)\n", magic_number);
		fprintf(file, "\t\t\t\tprintf(\"Marshal Error: Gen Test: Over wrote magic number\\n\");\n\n");
	}else
	{
		fprintf(file, "\t\t\tmarshal_print(to, NULL, FALSE);\n\n");
	}
	/*
	for(i = 0; i < to_param_count; i++)
	{
		for(j = 0; j < from_param_count && to_params[i].id != from_params[j].id; j++);
		if(j < from_param_count)
		{
			test = FALSE;
			vector = to_params[i].vector;
			if(vector > from_params[j].vector)
				vector = from_params[j].vector;
			if(to_params[i].type == MARSHAL_CTPT_TEXT && to_params[i].indirection)
				vector = from_params[j].vector;

			if(to_memory)
			{
				if(from_params[j].data_type != MARSHAL_TYPE_BOOLEAN && to_params[i].data_type != MARSHAL_TYPE_BOOLEAN)
				{
					if(from_params[j].type == MARSHAL_CTPT_NUMBER && to_params[i].type == MARSHAL_CTPT_NUMBER)
					{
						if(vector > 1)
						{
							fprintf(file, "\t\tfor(i = 0; i < %u && write_memory.%s[i] == i + %u; i++);\n", vector, marshal_code_gen_test_param_names[from_params[j].id], from_params[j].value);
							fprintf(file, "\t\tif(i < %u)\n", vector);
						}else
						{
							fprintf(file, "\t\tif(write_memory.%s", marshal_code_gen_test_param_names[from_params[j].id]);
							if(to_params[i].vector > 1 || to_params[i].indirection)
								fprintf(file, "[0]");
							fprintf(file, " != %u)\n", from_params[j].value);
						}
						test = TRUE;
					}else if(to_params[i].type == MARSHAL_CTPT_TEXT)
					{
						test = TRUE;
						if(from_params[j].type == MARSHAL_CTPT_NUMBER)
						{
							if(from_params[j].data_type == MARSHAL_TYPE_REAL16 || 
							   from_params[j].data_type == MARSHAL_TYPE_REAL32 || 
							   from_params[j].data_type == MARSHAL_TYPE_REAL64)
							fprintf(file, "\t\tstring = \"%f\";\n", (double)from_params[j].value);
							else
								fprintf(file, "\t\tstring = \"%u\";\n", from_params[j].value);
						}else
							fprintf(file, "\t\tstring = \"%s\";\n", marshal_code_gen_test_param_names[from_params[j].value]);
						if(to_params[i].type == MARSHAL_CTPT_TEXT && !to_params[i].indirection)
							vector = to_params[i].vector - 1;


						fprintf(file, "\t\tfor(i = 0; string[i] != 0 && string[i] == write_memory.%s[i]; i++);\n", marshal_code_gen_test_param_names[from_params[j].id]);
						fprintf(file, "\t\tif(write_memory.%s[i] != 0 && write_memory.%s[i] != \',\')\n", marshal_code_gen_test_param_names[from_params[j].id], marshal_code_gen_test_param_names[from_params[j].id]);
					}
				}
			}else
			{
				if(from_params[j].data_type != MARSHAL_TYPE_BOOLEAN && to_params[i].data_type != MARSHAL_TYPE_BOOLEAN)
				{
					if(from_params[j].type == MARSHAL_CTPT_NUMBER && to_params[i].type == MARSHAL_CTPT_NUMBER)
					{
						test = TRUE;
						fprintf(file, "\t\tif(marshal_uint64_root_get(to, \"%s\", ~0, NULL) != %u)\n", marshal_code_gen_test_param_names[from_params[j].id], from_params[j].value);
					}else if(to_params[i].type == MARSHAL_CTPT_TEXT)
					{
						test = TRUE;
						if(from_params[j].type == MARSHAL_CTPT_NUMBER)
						{
							if(from_params[j].data_type == MARSHAL_TYPE_REAL16 || 
							   from_params[j].data_type == MARSHAL_TYPE_REAL32 || 
							   from_params[j].data_type == MARSHAL_TYPE_REAL64)
							fprintf(file, "\t\tstring = \"%f\";\n", (double)from_params[j].value);
							else
								fprintf(file, "\t\tstring = \"%u\";\n", from_params[j].value);
						}else
							fprintf(file, "\t\tstring = \"%s\";\n", marshal_code_gen_test_param_names[from_params[j].value]);
						if(to_params[i].type == MARSHAL_CTPT_TEXT && !to_params[i].indirection)
							vector = to_params[i].vector - 1;

						
						fprintf(file, "\t\tstring2 = marshal_text_root_get_buffer(h, \"%s\", char string_buffer[64], MarshalAccessReturnCode *optional_return_code);;\n", marshal_code_gen_test_param_names[from_params[j].id]);
						fprintf(file, "\t\tfor(i = 0; string[i] != 0 && string[i] == string2[i]; i++);\n", marshal_code_gen_test_param_names[from_params[j].id]);
						fprintf(file, "\t\tif(string2[i] != 0 && string2[i] != \',\')\n", marshal_code_gen_test_param_names[from_params[j].id], marshal_code_gen_test_param_names[from_params[j].id]);
					}
				}
			}
			if(test)
			{
				fprintf(file, "\t\t\tprintf(\"Marshal Error: Gen Test: Failed to convert %s from ", marshal_code_gen_test_param_names[from_params[j].id]);
				if(from_params[j].indirection)
					fprintf(file, "*");
				fprintf(file, "%s",  marshal_type_c_names[from_params[j].data_type]);
				if(from_params[j].vector > 1)
					fprintf(file, "[%u]",  from_params[j].vector);
				fprintf(file, " to ");
				if(to_params[i].indirection)
					fprintf(file, "*");
				fprintf(file, "%s",  marshal_type_c_names[to_params[i].data_type]);
				if(to_params[i].vector > 1)
					fprintf(file, "[%u]",  to_params[i].vector);
				fprintf(file, " test id: %u\\n\");\n", test_id);
			}
		}
	}
	*/
	

	fprintf(file, "\n\t\t\t/* cleanup */\n\n");
//	if(to_memory)
//		fprintf(file, "\t\t\tmarshal_transform_struct_free(to, MARSHAL_TYPE_ROOT_STRUCT, &write_memory, 1);\n");
	fprintf(file, "\t\t\tmarshal_transform_destroy(cache);\n");
	fprintf(file, "\t\t}\n");
	fprintf(file, "\t\tmarshal_handle_free(from);\n");
	fprintf(file, "\t\tmarshal_handle_free(to);\n");
	fprintf(file, "\t}\n");
}

//  marshal_code_gen_test_param_names[]

uint marshal_code_gen_test_select_params(MarshalCodeTestParam params[16], uint seed, uint size, boolean memory, boolean text_enables, boolean orderd_enums_enabled, boolean unorderd_enums_enabled, boolean unions_enabled)
{
	boolean used[26];
	uint i, count, type, counter, enum_count = 0, compound_count = 0;
	MarshalTypeID unorderd = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD;
	MarshalTypeID orderd = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD;
	boolean compund_is_union;
	count = size;
	size = size * 2;

	for(i = 0; i < 26; i++)
		used[i] = FALSE;
	for(i = 0; i < count; i++)
	{
		type = marshal_code_gen_randi(seed++) % 5;
		if(type == 0 && text_enables)
		{
			params[i].type = MARSHAL_CTPT_TEXT;
			params[i].data_type = MARSHAL_TYPE_TEXT;
		}else if(type == 1 && enum_count < 2 && (orderd_enums_enabled || unorderd_enums_enabled))
		{
			enum_count++;
			params[i].type = MARSHAL_CTPT_ENUM;
			if(marshal_code_gen_randf(seed++) > 0.5 && unorderd_enums_enabled)
			{
				params[i].data_type = unorderd;
				unorderd += MARSHAL_TYPE_CUSTOM_ID_GAP;
			}else
			{
				params[i].data_type = orderd;
				orderd += MARSHAL_TYPE_CUSTOM_ID_GAP;
			}
		}else if(type == 3 && !memory)
		{
			params[i].type = MARSHAL_CTPT_VOID;
			params[i].data_type = MARSHAL_TYPE_POINTER_NUMBER;
		}else
		{
			params[i].type = MARSHAL_CTPT_NUMBER;
			params[i].data_type = marshal_code_gen_randi(seed++) % MARSHAL_TYPE_END_OF_NUMBERS;
		}
		params[i].dependent = FALSE;
		params[i].indirection = marshal_code_gen_randf(seed++) > 0.7;
		params[i].vector = 0;
		if(marshal_code_gen_randf(seed++) > 0.7 || (!params[i].indirection && params[i].type == MARSHAL_CTPT_TEXT))
			params[i].vector = 2 + marshal_code_gen_randi(seed++) % 3;
		params[i].id = marshal_code_gen_randi(seed++) % size;
		while(used[params[i].id])
			params[i].id = (params[i].id + 1) % size;
		used[params[i].id] = TRUE;
		params[i].value = marshal_code_gen_randi(seed++) % MARSHAL_CODE_GEN_TEST_PARAM_NAME_COUNT;
		if(params[i].type == MARSHAL_CTPT_VOID)
		{
			params[i].indirection = TRUE;
			params[i].vector = TRUE;
		}
	}

	count >>= 1;
	i = count + marshal_code_gen_randi(seed++) % count;
	params[i].type = MARSHAL_CTPT_COMPOUND;	
	if(compund_is_union = (marshal_code_gen_randf(seed++) > 0.5 && unions_enabled))
	{
		params[i].data_type = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_UNION;
		params[i].vector = 0;
		params[i].indirection = 0;
		type = count + (i + 1 + marshal_code_gen_randi(seed++) % (count - 1)) % count;
		params[type].type = MARSHAL_CTPT_TYPE;
		params[type].value = marshal_code_gen_randi(seed++) % count;
		params[type].data_type = marshal_code_gen_randi(seed++) % MARSHAL_TYPE_END_OF_INTEGERS;
		params[type].vector = 0;
		params[type].id = params[i].id;
		params[type].indirection = 0;
	}else
	{
		params[i].data_type = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_STRUCT;
		if(!memory)
		{
			params[i].vector = 0;
			params[i].indirection = TRUE;
		}
	}
	for(i = 0; i < count * 2; i++)
	{
		if(params[i].indirection && marshal_code_gen_randf(seed++) > 0.5)
		{
			if(compund_is_union)
				counter = count + marshal_code_gen_randi(seed++) % count;
			else
				counter = (i / count) * count + marshal_code_gen_randi(seed++) % count;
			if(!params[counter].indirection && params[counter].type != MARSHAL_CTPT_TYPE && params[counter].type != MARSHAL_CTPT_COMPOUND)
			{
				params[counter].type = MARSHAL_CTPT_COUNTER;
				params[counter].data_type = marshal_code_gen_randi(seed++) % MARSHAL_TYPE_END_OF_INTEGERS;
				params[counter].value = params[i].vector;
				params[counter].vector = 0;
				params[counter].id = params[i].id;
				params[i].dependent = TRUE;
			}
		}
	}
	return count * 2;
}

void marshal_generated_test(void);
void marshal_code_gen_test_hand_written_test();

void marshal_code_gen_test()
{
	FILE *file;
	MarshalCodeTestParam from_params[16], to_params[16], from_sub_params[16], to_sub_params[16];
	uint i, j, k, from_param_count, to_param_count, seed = 8801, size = 8, test_id, test_count = 100;
	boolean decalaration = TRUE, enable_from_randomized, enable_to_randomized, from_memory, to_memory, from_is_union, to_is_union;
	boolean text_enables, orderd_enums_enabled, unorderd_enums_enabled, unions_enables;
//	marshal_code_gen_test_hand_written_test();
//	marshal_generated_test();
	file = stdout;
	file = fopen("C:/Mergesource/marshal_test_generated.c", "w");
	fprintf(file, "#include <string.h>\n");
	fprintf(file, "#include \"forge.h\"\n");
	fprintf(file, "#define MARSHAL_INTERNAL\n");
	fprintf(file, "#include \"marshal.h\"\n");
	fprintf(file, "/* Code generated by marshal_code_gen_test.c. Do not hand edit. */\n\n");

	fprintf(file, "void marshal_generated_test(void)\n{\n");


	enable_from_randomized = FALSE;
	enable_to_randomized = FALSE;
	from_memory = TRUE;
	to_memory = FALSE;
	text_enables = TRUE;
	orderd_enums_enabled = TRUE;
	unorderd_enums_enabled = TRUE;
	unions_enables = TRUE;

	for(i = 0; i < test_count; i++)
	{	
		test_id = seed;
		if(enable_from_randomized)
			from_memory = marshal_code_gen_randf(seed++) > 0.5;
		if(enable_to_randomized)
			to_memory = marshal_code_gen_randf(seed++) > 0.5;

		fprintf(file, "\t\t\t/* test for test_id %u from", test_id);
		if(from_memory)
			fprintf(file, "memory to");
		else
			fprintf(file, "marshal to");
		if(to_memory)
			fprintf(file, "memory */\n\n");
		else
			fprintf(file, "marshal */\n\n");


		from_param_count = marshal_code_gen_test_select_params(from_params, seed, size, from_memory, text_enables, orderd_enums_enabled, unorderd_enums_enabled, unions_enables);
		seed += 400;
		to_param_count = marshal_code_gen_test_select_params(to_params, seed, size, to_memory, text_enables, orderd_enums_enabled, unorderd_enums_enabled, unions_enables);
		seed += 400;
	/*	for(j = 0; j < 4; j++)
			marshal_code_gen_test_generate_test(file, from_params, from_param_count, j & 1,
														 to_params, to_param_count, j & 2, test_id, test_count == 1);*/
		marshal_code_gen_test_generate_test(file, from_params, from_param_count, from_param_count >> 1, from_memory, 
														to_params, to_param_count, to_param_count >> 1, to_memory, test_id, test_count == 1);
	}
	fprintf(file, "}\n");
	if(file != stdout)
		fclose(file);
	exit(0);
	i = 0;
}



void marshal_code_gen_test_hand_written_test()
{
		MarshalHandleHeader *from;
		MarshalHandleHeader *to;
		boolean delta_array[4] = {21, 22, 23, 24};
		char *from_struct =
			"struct{\n"
			"	int8 *bravo;\n"
			"	int64 alpha;\n"
			"}root;\n";
;
		char *to_struct =
			"struct{\n"
			"	int32 november;\n"
			"	int8 oskar;\n"
			"}MyStruct;\n"
			"struct{\n"
			"	uint64 protect = 42;\n"
			"	uint8 bravo;\n"
			"	int32 alpha;\n"
			"	MyStruct struct;\n"
			"}root;\n";
;

		typedef union{
			int32 *november;
			int8 *oskar;
		}MyUnion;
		struct{
			uint64 protect;
			uint8 bravo;
			int32 alpha;
		}write_memory;
		MarshalAllocationID allocation_id;
		MarshalInstructionCache *cache;
		MarshalAccessReturnCode return_code;
		char *string, *string2, string_buffer[64];
		uint8 *bytes;

		uint i;

		to = marshal_parser_from_c_code(to_struct, 0, TRUE);
		marshal_print(to, NULL, FALSE);
		return;

			/* set up marshal data structures */


		from = marshal_parser_from_c_code(from_struct, 0, FALSE);
		to = marshal_parser_from_c_code(to_struct, 0, TRUE);
		cache = marshal_transform_create(from, to, FALSE, TRUE);

			/* initialize data */

		bytes = marshal_allocation_allocate(from, 4, MARSHAL_TYPE_INT8, &allocation_id, NULL, 0, TRUE);
		bytes[0] = 'H';
		bytes[1] = 'i';
		bytes[2] = '!';	
		bytes[3] = '\0';
		if(MARSHAL_ARC_SUCCESS != (return_code = marshal_pointer_set(from, MARSHAL_ALLOCATION_ROOT_ID, "bravo", allocation_id)))
			printf("Error initializing value foxtrot with return code %u\n", return_code);

		marshal_int64_root_set(from, "alpha", 5555);

		marshal_print(from, NULL, FALSE);

			/* transform the memory */


		memset(&write_memory, 0, sizeof write_memory);
		write_memory.protect = 10000;

		if(cache != NULL)
		{
			marshal_transform(cache, from, to, NULL, (uint8 *)&write_memory);

		//	marshal_transform_struct_free(to, MARSHAL_TYPE_ROOT_STRUCT, &write_memory, 1);
			marshal_transform_destroy(cache);
		}
		marshal_handle_free(from);
		marshal_handle_free(to);
	}