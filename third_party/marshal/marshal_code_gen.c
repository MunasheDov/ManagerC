
#include <string.h>
#include "forge.h"
#define MARSHAL_INTERNAL
#include "marshal.h"

#ifdef DEPRECATED

char *marshal_code_gen_type_names[] = {"int8",
									"int16",
									"int32",
									"int64",
									"uint8",
									"uint16",
									"uint32",
									"uint64",
									"uint8", // bound
									"uint16",
									"uint32",
									"uint64",
									"float", // float16
									"float",
									"double",
									"char", // text
									"uint8"}; // id
char *marshal_code_gen_type_strings[] = {"int8",
									"int16",
									"int32",
									"int64",
									"uint8",
									"uint16",
									"uint32",
									"uint64",
									"bound8", // bound
									"bound16",
									"bound32",
									"bound64",
									"real16", // float16
									"real32",
									"real64",
									"string", // text
									"id"}; // id


char *marshal_code_gen_type_string_max[] = {"127",// "int8",
									"32767",
									"2147483647",
									"9223372036854775807",
									"255",//"uint8",
									"65535",//"uint16",
									"4294967295",//"uint32",
									"18446744073709551615",
									"255", // bound
									"65535",
									"4294967295",
									"18446744073709551615"};

char *marshal_code_gen_type_string_min[] = {"128",// "int8",
									"32768",
									"2147483647",
									"9223372036854775808lli",
									"0",//"uint8",
									"0",//"uint16",
									"0",//"uint32",
									"0",
									"0", // bound
									"0",
									"0",
									"0"};

int marshal_code_gen_type_bound_max[] = {0,// "int8",
									2,
									4,
									6,
									1,//"uint8",
									3,//"uint16",
									4,//"uint32",
									7,
									1, // bound
									3,
									4,
									7};

int marshal_code_gen_type_bound_min[] = {1,// "int8",
									2,
									3,
									4,
									0,//"uint8",
									0,//"uint16",
									0,//"uint32",
									0,
									0, // bound
									0,
									0,
									0};



void marshal_code_gen_functions(FILE *f, MarshalType read_type, MarshalType write_type, boolean vector)
{
	char *tab = "\t";
	uint i;
	if(vector)
		fprintf(f, "void marshal_generated_%s_to_%s_vector(void *read, void *write, uint size)\n", marshal_code_gen_type_strings[read_type], marshal_code_gen_type_strings[write_type]);
	else
		fprintf(f, "void marshal_generated_%s_to_%s(void *read, void *write)\n", marshal_code_gen_type_strings[read_type], marshal_code_gen_type_strings[write_type]);
	fprintf(f, "{\n");

	if(read_type == MARSHAL_TYPE_REAL16 || write_type == MARSHAL_TYPE_REAL16)
		fprintf(f, "\tuint16 tmp;\n");
	fprintf(f, "\t%s read_value;\n", marshal_code_gen_type_names[read_type]);
	fprintf(f, "\t%s write_value;\n", marshal_code_gen_type_names[write_type]);
	if(vector)
	{
		fprintf(f, "\t%s *end;\n", marshal_code_gen_type_names[write_type]);
		fprintf(f, "\tend = (%s *)write + size;\n", marshal_code_gen_type_names[write_type]);
		fprintf(f, "\twhile(end != write)\n\t{\n");
		tab = "\t\t";
	}
	if(read_type == MARSHAL_TYPE_REAL16)
	{
		fprintf(f, "%smemcpy(&tmp, read, sizeof(uint16));\n", tab);
		fprintf(f, "%sread_value = marshal_float16_to_float32(tmp);\n", tab);
	}else
		fprintf(f, "%smemcpy(&read_value, read, sizeof(%s));\n", tab, marshal_code_gen_type_names[read_type]);
	
	if(read_type >= MARSHAL_TYPE_BOUND_UINT8 && read_type <= MARSHAL_TYPE_BOUND_UINT64 && 
			write_type >= MARSHAL_TYPE_BOUND_UINT8 && write_type <= MARSHAL_TYPE_BOUND_UINT64)
	{
		if(read_type > write_type)
		{
			fprintf(f, "%swrite_value = (%s)(read_value >> %u);\n", tab, marshal_code_gen_type_names[write_type], (uint)(marshal_type_size[read_type] - marshal_type_size[write_type]) * 8);
		}else
		{
			fprintf(f, "%swrite_value = (%s)read_value", tab, marshal_code_gen_type_names[write_type]);
			for(i = marshal_type_size[read_type]; i < marshal_type_size[write_type]; i += marshal_type_size[read_type])
				fprintf(f, " | ((%s)read_value << %u)", marshal_code_gen_type_names[write_type], (uint)(i * 8));
			fprintf(f, ";\n");
		}
	}else if(read_type >= MARSHAL_TYPE_BOUND_UINT8 && read_type <= MARSHAL_TYPE_BOUND_UINT64 && 
			write_type >= MARSHAL_TYPE_REAL16 && write_type <= MARSHAL_TYPE_REAL64)
	{
		fprintf(f, "%swrite_value = (%s)read_value / (%s)%s.0;\n", tab, marshal_code_gen_type_names[write_type], marshal_code_gen_type_names[write_type], marshal_code_gen_type_string_max[read_type]);
	
	}else if(write_type >= MARSHAL_TYPE_BOUND_UINT8 && write_type <= MARSHAL_TYPE_BOUND_UINT64 && 
			read_type >= MARSHAL_TYPE_REAL16 && read_type <= MARSHAL_TYPE_REAL64)
	{
		fprintf(f, "%swrite_value = (%s)read_value * (%s)%s.0;\n", tab, marshal_code_gen_type_names[write_type], marshal_code_gen_type_names[write_type], marshal_code_gen_type_string_max[read_type]);
	
	}else if(read_type < MARSHAL_TYPE_REAL16 && write_type < MARSHAL_TYPE_REAL16)
	{
		if(marshal_code_gen_type_bound_max[read_type] > marshal_code_gen_type_bound_max[write_type])
		{
			fprintf(f, "%sif(read_value > (%s)%s)\n", tab, marshal_code_gen_type_names[read_type], marshal_code_gen_type_string_max[write_type]);
			fprintf(f, "%s\tread_value = (%s)%s;\n", tab, marshal_code_gen_type_names[read_type], marshal_code_gen_type_string_max[write_type]);
		}
		if(marshal_code_gen_type_bound_min[read_type] > marshal_code_gen_type_bound_min[write_type])
		{			
			fprintf(f, "%sif(read_value < (%s)%s)\n", tab, marshal_code_gen_type_names[read_type], marshal_code_gen_type_string_min[write_type]);
			fprintf(f, "%s\tread_value = (%s)%s;\n", tab, marshal_code_gen_type_names[read_type], marshal_code_gen_type_string_min[write_type]);
		}
		fprintf(f, "%swrite_value = (%s)read_value;\n", tab, marshal_code_gen_type_names[write_type]);
	}else 
		fprintf(f, "%swrite_value = (%s)read_value;\n", tab, marshal_code_gen_type_names[write_type]);


		
	if(write_type == MARSHAL_TYPE_REAL16)
	{
		fprintf(f, "%stmp = marshal_float32_to_float16(read_value);\n", tab);
		fprintf(f, "%smemcpy(write, &tmp, sizeof(uint16));\n", tab);
	}else
		fprintf(f, "%smemcpy(write, &write_value, sizeof(%s));\n", tab, marshal_code_gen_type_names[write_type]);
	if(vector)
	{
		fprintf(f, "%s((%s *)read)++;\n", tab, marshal_code_gen_type_names[read_type]);
		fprintf(f, "%s((%s *)write)++;\n", tab, marshal_code_gen_type_names[write_type]);
		fprintf(f, "\t}\n");
	}
	fprintf(f, "}\n\n");
}



void marshal_code_gen()
{
	FILE *file;
	uint i, j;
	file = stdout;
	file = fopen("C:/Mergesource/marshal_generated.c", "w");
	fprintf(file, "#include <string.h>\n");
	fprintf(file, "#include \"forge.h\"\n");
	fprintf(file, "/* Code generated by marshal_code_gen.c. Do not hand edit. */\n\n");
	/*
	for(i = MARSHAL_TYPE_BOUND_UINT8; i <= MARSHAL_TYPE_BOUND_UINT64; i++)
	{
		if(marshal_code_gen_type_strings[i] != NULL)
		{
			for(j = MARSHAL_TYPE_BOUND_UINT8; j <= MARSHAL_TYPE_BOUND_UINT64; j++)
			{
				if(i != j && marshal_code_gen_type_strings[j] != NULL)	
				{
					marshal_code_gen_functions(file, j, i, FALSE);
					marshal_code_gen_functions(file, j, i, TRUE);
				}
			}
		}
	}*/

	for(i = 0; i < MARSHAL_TYPE_END_OF_NUMBERS; i++)
	{
		if(marshal_code_gen_type_strings[i] != NULL)
		{
			for(j = 0; j < MARSHAL_TYPE_END_OF_NUMBERS; j++)
			{
				if(i != j && marshal_code_gen_type_strings[j] != NULL)	
				{
					marshal_code_gen_functions(file, j, i, FALSE);
					marshal_code_gen_functions(file, j, i, TRUE);
				}
			}
		}
	}
	fprintf(file, "void (*marshal_generated_lookup_table[])(void *read, void *write) = {\n");

	for(i = 0; i < MARSHAL_TYPE_END_OF_NUMBERS; i++)
	{
		for(j = 0; j < 16; j++)
		{
			if(j < MARSHAL_TYPE_END_OF_NUMBERS && i != j && marshal_code_gen_type_strings[j] != NULL && marshal_code_gen_type_strings[i] != NULL)
				fprintf(file, "\t\t\t\t\t\tmarshal_generated_%s_to_%s,\n", marshal_code_gen_type_strings[i], marshal_code_gen_type_strings[j]);
			else
				fprintf(file, "\t\t\t\t\t\tNULL,\n");
		}
	}
	fprintf(file, "\t\t\t\t\t\tNULL};\n");

	fprintf(file, "void (*marshal_generated_lookup_table_vector[])(void *read, void *write, uint size) = {\n");

	for(i = 0; i < MARSHAL_TYPE_END_OF_NUMBERS; i++)
	{
		for(j = 0; j < 16; j++)
		{
			if(j < MARSHAL_TYPE_END_OF_NUMBERS && i != j && marshal_code_gen_type_strings[j] != NULL && marshal_code_gen_type_strings[i] != NULL)
				fprintf(file, "\t\t\t\t\t\tmarshal_generated_%s_to_%s_vector,\n", marshal_code_gen_type_strings[i], marshal_code_gen_type_strings[j]);
			else
				fprintf(file, "\t\t\t\t\t\tNULL,\n");
		}
	}
	fprintf(file, "\t\t\t\t\t\tNULL};\n");
	if(file != stdout)
		fclose(file);
	i = 0;

}

#endif