#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#define MARSHAL_INTERNAL
#include "marshal.h"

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
									"boolean",
									"char", // text	
									"void",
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
									"boolean",
									"string", // text
									"void",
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
									"2147483648",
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

typedef enum{
	MARSHAL_CGE_LITTLE_ENDIAN,
	MARSHAL_CGE_BIG_ENDIAN_READ,
	MARSHAL_CGE_BIG_ENDIAN_WRITE,
	MARSHAL_CGE_BIG_ENDIAN_READ_WRITE,
	MARSHAL_CGE_COUNT
}MarshalCodeGenEndianess;

typedef enum{
	MARSHAL_CGET_NONE,
	MARSHAL_CGET_DOUBLE,
	MARSHAL_CGET_INTEGER,
	MARSHAL_CGET_COUNT
}MarshalCodeGenExpressionType;

unsigned short marshal_float32_to_float16(float value)
{
	union{unsigned int integer; float real; }convert;
	int sign, exponent, sig, t, a, b;
	convert.real = value;

	sign = (convert.integer >> 16) & 0x00008000;
	exponent = ((convert.integer >> 23) & 0x000000ff) - (127 - 15);
	sig = convert.integer & 0x007fffff;

	if(exponent <= 0)
	{
		if(exponent < -10)
			return sign;
		sig = sig | 0x00800000;
		t = 14 - exponent;
		a = (1 << (t - 1)) - 1;
		b = (sig >> t) & 1;

		sig = (sig + a + b) >> t;
		return sign | sig;
	} else if(exponent == 0xff - (127 - 15))
	{
		if(sig == 0)
			return sign | 0x7c00;
		else
		{
			sig >>= 13;
			return sign | 0x7c00 | sig | (sig == 0);
		}
	} else
	{
		sig = sig + 0x00000fff + ((sig >> 13) & 1);

		if(sig & 0x00800000)
		{
			sig = 0;
			exponent += 1;
		}
		if(exponent > 30)
			return sign | 0x7c00;	/*inf*/
		return sign | (exponent << 10) | (sig >> 13);
	}
}

float marshal_float16_to_float32(unsigned short value)
{
	union{unsigned int integer; float real; }convert;
	int sign, exponent, sig;
	sign = (value >> 15) & 0x00000001;
	exponent = (value >> 10) & 0x0000001f;
	sig = value & 0x000003ff;

	if(exponent == 0)
	{
		if(sig == 0)
		{
			convert.integer = sign << 31;
			return convert.real;
		} else
		{
			while(!(sig & 0x00000400))
			{
				sig <<= 1;
				exponent -= 1;
			}
			exponent += 1;
			sig &= ~0x00000400;
		}
	} else if(exponent == 31)
	{
		if(sig == 0)
		{
			convert.integer = (sign << 31) | 0x7f800000;
			return convert.real;
		} else
		{
			convert.integer = (sign << 31) | 0x7f800000 | (sig << 13);
			return convert.real;
		}
	}

	exponent = exponent + (127 - 15);
	sig = sig << 13;

	convert.integer = (sign << 31) | (exponent << 23) | sig;
	return convert.real;
}


void marshal_code_gen_switch_functions(FILE *f, MarshalCodeGenEndianess endianess, MarshalCodeGenExpressionType expression)
{
	char *tab = "\t\t\t", read_name[64], write_name[64], *n;
	MarshalType read_type, write_type, converted_type, type_count = MARSHAL_TYPE_END_OF_NUMBERS;
	size_t i;

	fprintf(f, "void marshal_generated_conversion");

	if(endianess & MARSHAL_CGE_BIG_ENDIAN_READ)
		fprintf(f, "_read");
	if(endianess & MARSHAL_CGE_BIG_ENDIAN_WRITE)
		fprintf(f, "_write");

	if(expression == MARSHAL_CGET_DOUBLE)
		fprintf(f, "_real");
	if(expression == MARSHAL_CGET_INTEGER)
		fprintf(f, "_integer");

	fprintf(f, "(uint8 *read, uint8 *write, uint8 types, size_t vector");
	if(expression == MARSHAL_CGET_DOUBLE)
		fprintf(f, ", double mult, double add");
	if(expression == MARSHAL_CGET_INTEGER)
	{
		fprintf(f, ", uint64 mult, uint64 divide, uint64 add, uint64 subtract, uint64 second_mult, uint64 second_div");
		type_count = MARSHAL_TYPE_END_OF_INTEGERS;
	}
	fprintf(f, ")\n{\n\tuint8 *end;\n");
	fprintf(f, "\tint8 value_int8;\n");
	fprintf(f, "\tint16 value_int16;\n");
	fprintf(f, "\tint32 value_int32;\n");
	fprintf(f, "\tint64 value_int64;\n");
	fprintf(f, "\tuint8 value_uint8;\n");
	fprintf(f, "\tuint16 value_uint16;\n");
	fprintf(f, "\tuint32 value_uint32;\n");
	fprintf(f, "\tuint64 value_uint64;\n");
	fprintf(f, "\tfloat value_float;\n");
	fprintf(f, "\tdouble value_double;\n");
	fprintf(f, "\tboolean value_boolean;\n");
	if(endianess != MARSHAL_CGE_LITTLE_ENDIAN)
	{
		fprintf(f, "\tunion{int16 value_int16; uint16 value_uint16; uint8 array[2];}merge_union16;\n");
		fprintf(f, "\tunion{int32 value_int32; uint32 value_uint32; float value_float; uint8 array[4];}merge_union32;\n");
		fprintf(f, "\tunion{int64 value_int64; uint64 value_uint64; double value_double; uint8 array[8];}merge_union64;\n");
	}

	fprintf(f, "\n\tswitch(types)\n");
	fprintf(f, "\t{\n");
	type_count = 16;
	for(write_type = 0; write_type < type_count; write_type++)
	{
		for(read_type = 0; read_type < type_count; read_type++)
		{
			fprintf(f, "\t\tcase %s | (%s << 4) : \n", marshal_type_enum_names[read_type], marshal_type_enum_names[write_type]);
			tab = "\t\t\t";
			if(expression == MARSHAL_CGET_NONE && (((endianess == MARSHAL_CGE_LITTLE_ENDIAN || endianess == MARSHAL_CGE_BIG_ENDIAN_READ_WRITE) && read_type == write_type) || (marshal_type_size[read_type] == 1 && read_type == write_type)))
			{
				fprintf(f, "%smemcpy(write, read, sizeof(%s) * vector);\n", tab, marshal_code_gen_type_names[read_type]);
			}else
			{
				fprintf(f, "%sfor(end = read + vector * sizeof(%s); end != read;)\n", tab, marshal_code_gen_type_names[read_type]);
				fprintf(f, "%s{\n", tab);
				tab = "\t\t\t\t";
				n = marshal_code_gen_type_names[read_type];
				if(read_type == MARSHAL_TYPE_REAL16)
					n = marshal_code_gen_type_names[MARSHAL_TYPE_UINT16];

				if((endianess & MARSHAL_CGE_BIG_ENDIAN_READ) && marshal_type_size[read_type] > 1)
					sprintf(read_name, "merge_union%u.value_%s", (uint)(8 * marshal_type_size[read_type]), n);
				else
					sprintf(read_name, "value_%s", n);



				if(marshal_type_size[write_type] == 1)
					sprintf(write_name, "*write");
				else if(write_type == MARSHAL_TYPE_REAL16)					
					sprintf(write_name, "value_float");
				else if((endianess & MARSHAL_CGE_BIG_ENDIAN_WRITE) && marshal_type_size[write_type] > 1)
					sprintf(write_name, "merge_union%u.value_%s", (uint)(8 * marshal_type_size[write_type]), marshal_code_gen_type_names[write_type]);
				else
					sprintf(write_name, "value_%s", marshal_code_gen_type_names[write_type]);

			/*	if(read_type == MARSHAL_TYPE_REAL16)
				{
					fprintf(f, "%smemcpy(&value_uint16, read, sizeof(uint16));\n", tab);
					fprintf(f, "%svalue_%s = marshal_float16_to_float32(value_uint16);\n", tab, write_name);
				}*/

				if((endianess & MARSHAL_CGE_BIG_ENDIAN_READ) && 1 < marshal_type_size[read_type])
				{
					if(2 == marshal_type_size[read_type])
					{
						fprintf(f, "%smerge_union16.value_uint16 = (((uint16)read[1]) << 8)\n", tab);
						fprintf(f, "%s\t\t\t\t | (uint16)read[0];\n", tab);
					}
					if(4 == marshal_type_size[read_type])
					{
						fprintf(f, "%smerge_union32.value_uint32 = (((uint32)read[3]) << 24)\n", tab);
						fprintf(f, "%s\t\t\t\t | (((uint32)read[2]) << 16)\n", tab);
						fprintf(f, "%s\t\t\t\t | (((uint32)read[1]) << 8)\n", tab);
						fprintf(f, "%s\t\t\t\t | (uint32)read[0];\n", tab);
					}
					if(8 == marshal_type_size[read_type])
					{
						fprintf(f, "%smerge_union64.value_uint64 = (((uint64)read[7]) << 56)\n", tab);
						fprintf(f, "%s\t\t\t\t | (((uint64)read[6]) << 48)\n", tab);
						fprintf(f, "%s\t\t\t\t | (((uint64)read[5]) << 40)\n", tab);
						fprintf(f, "%s\t\t\t\t | (((uint64)read[4]) << 32)\n", tab);
						fprintf(f, "%s\t\t\t\t | (((uint64)read[3]) << 24)\n", tab);
						fprintf(f, "%s\t\t\t\t | (((uint64)read[2]) << 16)\n", tab);
						fprintf(f, "%s\t\t\t\t | (((uint64)read[1]) << 8)\n", tab);
						fprintf(f, "%s\t\t\t\t | (uint64)read[0];\n", tab);
					}
				}
				else if (read_type == MARSHAL_TYPE_REAL16)
					fprintf(f, "%smemcpy(&%s, read, sizeof(uint16));\n", tab, read_name);
				else if (1 < marshal_type_size[read_type])
					fprintf(f, "%smemcpy(&%s, read, sizeof(%s));\n", tab, read_name, marshal_code_gen_type_names[read_type]);
				else
					fprintf(f, "%s%s = *read;\n", tab, read_name);

				converted_type = read_type;
				if(read_type == MARSHAL_TYPE_REAL16)
				{
					fprintf(f, "%svalue_float = marshal_float16_to_float32(%s);\n", tab, read_name);
					sprintf(read_name, "value_float");
					converted_type = MARSHAL_TYPE_REAL16;
				}
				if(expression == MARSHAL_CGET_DOUBLE)
				{
					if(read_type != MARSHAL_TYPE_REAL64)
					{
						fprintf(f, "%svalue_double = (double)%s;\n", tab, read_name);
						sprintf(read_name, "value_double");
					}
					converted_type = MARSHAL_TYPE_REAL64;
					fprintf(f, "%s%s = %s * mult + add;\n", tab, read_name, read_name);
				}
				if(expression == MARSHAL_CGET_INTEGER)
				{
					if(read_type != MARSHAL_TYPE_INT64 &&
						read_type != MARSHAL_TYPE_UINT64)
					{
						fprintf(f, "%svalue_int64 = (int64)%s;\n", tab, read_name);
						sprintf(read_name, "value_int64");
						converted_type = MARSHAL_TYPE_INT64;
					}
					if(converted_type == MARSHAL_TYPE_INT64)
						fprintf(f, "%s%s = (((%s * mult) / divide) + add - subtract) * second_mult / second_div;\n", tab, read_name, read_name);
					else
						fprintf(f, "%s%s = (((%s * mult) / divide) + add - subtract) * second_mult / second_div;\n", tab, read_name, read_name);
				}
				if(write_type == MARSHAL_TYPE_BOOLEAN)
				{
					fprintf(f, "%s%s = %s != 0;\n", tab, write_name, read_name);
				}else if(converted_type >= MARSHAL_TYPE_BOOLEAN)
				{
					if(write_type >= MARSHAL_TYPE_BOUND_UINT8 && write_type <= MARSHAL_TYPE_BOUND_UINT64)
						fprintf(f, "%s%s = !!%s * (~(%s)0);\n", tab, write_name, read_name, marshal_code_gen_type_names[converted_type]);
					else
						fprintf(f, "%s%s = %s;\n", tab, write_name, read_name);

				}else if(converted_type >= MARSHAL_TYPE_BOUND_UINT8 && converted_type <= MARSHAL_TYPE_BOUND_UINT64 &&
						write_type >= MARSHAL_TYPE_BOUND_UINT8 && write_type <= MARSHAL_TYPE_BOUND_UINT64)
				{
					if(converted_type > write_type)
					{
						fprintf(f, "%s%s = (%s)(%s >> %u);\n", tab, write_name, marshal_code_gen_type_names[write_type], read_name, (uint)(marshal_type_size[converted_type] - marshal_type_size[write_type]) * 8);
					}else
					{
						fprintf(f, "%s%s = (%s)%s", tab, write_name, marshal_code_gen_type_names[write_type], read_name);
						for(i = marshal_type_size[converted_type]; i < marshal_type_size[write_type]; i += marshal_type_size[converted_type])
							fprintf(f, " | ((%s)%s << %u)", marshal_code_gen_type_names[write_type], read_name, (uint)(i * 8));
						fprintf(f, ";\n");
					}
				}else if(converted_type >= MARSHAL_TYPE_BOUND_UINT8 && converted_type <= MARSHAL_TYPE_BOUND_UINT64 &&
						write_type >= MARSHAL_TYPE_REAL16 && write_type <= MARSHAL_TYPE_REAL64)
				{
					fprintf(f, "%s%s = (%s)%s / (%s)%s.0;\n", tab, write_name, marshal_code_gen_type_names[write_type], read_name, marshal_code_gen_type_names[write_type], marshal_code_gen_type_string_max[read_type]);
	
				}else if(write_type >= MARSHAL_TYPE_BOUND_UINT8 && write_type <= MARSHAL_TYPE_BOUND_UINT64 && 
					converted_type >= MARSHAL_TYPE_REAL16 && converted_type <= MARSHAL_TYPE_REAL64)
				{
					fprintf(f, "%s%s = (%s)(%s * %s.0);\n", tab, write_name, marshal_code_gen_type_names[write_type], read_name, marshal_code_gen_type_string_max[write_type]);
	
				}else if(converted_type < MARSHAL_TYPE_REAL16 && write_type < MARSHAL_TYPE_REAL16)
				{
					if(marshal_code_gen_type_bound_max[converted_type] > marshal_code_gen_type_bound_max[write_type])
					{
						fprintf(f, "%sif(%s > (%s)%s)\n", tab, read_name, marshal_code_gen_type_names[converted_type], marshal_code_gen_type_string_max[write_type]);
						fprintf(f, "%s\t%s = (%s)%s;\n", tab, read_name, marshal_code_gen_type_names[converted_type], marshal_code_gen_type_string_max[write_type]);
					}
					if(marshal_code_gen_type_bound_min[converted_type] > marshal_code_gen_type_bound_min[write_type])
					{			
						fprintf(f, "%sif(%s < -(%s)%s)\n", tab, read_name, marshal_code_gen_type_names[converted_type], marshal_code_gen_type_string_min[write_type]);
						fprintf(f, "%s\t%s = -(%s)%s;\n", tab, read_name, marshal_code_gen_type_names[converted_type], marshal_code_gen_type_string_min[write_type]);
					}
					fprintf(f, "%s%s = (%s)%s;\n", tab, write_name, marshal_code_gen_type_names[write_type], read_name);
				}else 
					fprintf(f, "%s%s = (%s)%s;\n", tab, write_name, marshal_code_gen_type_names[write_type], read_name);

				if(write_type == MARSHAL_TYPE_REAL16)
				{
					if((endianess & MARSHAL_CGE_BIG_ENDIAN_WRITE))
					{
						fprintf(f, "%smerge_union16.value_uint16 = marshal_float32_to_float16(value_float);\n", tab);
						fprintf(f, "%swrite[0] = (uint8)(merge_union16.value_uint16 & 0xFF);\n", tab);
						fprintf(f, "%swrite[1] = (uint8)((merge_union16.value_uint16 >> 8) & 0xFF);\n", tab);
					}else
					{
						fprintf(f, "%svalue_uint16 = marshal_float32_to_float16(value_float);\n", tab);			
						fprintf(f, "%smemcpy(write, &value_uint16, sizeof(uint16));\n", tab);
					}
				}
				else if(1 != marshal_type_size[write_type])
				{
					if((endianess & MARSHAL_CGE_BIG_ENDIAN_WRITE))
					{
						if(2 == marshal_type_size[write_type])
						{
							fprintf(f, "%swrite[0] = (uint8)(merge_union16.value_uint16 & 0xFF);\n", tab);
							fprintf(f, "%swrite[1] = (uint8)((merge_union16.value_uint16 >> 8) & 0xFF);\n", tab);
						}
						if(4 == marshal_type_size[write_type])
						{
							fprintf(f, "%swrite[0] = (uint8)(merge_union32.value_uint32 & 0xFF);\n", tab);
							fprintf(f, "%swrite[1] = (uint8)((merge_union32.value_uint32 >> 8) & 0xFF);\n", tab);
							fprintf(f, "%swrite[2] = (uint8)((merge_union32.value_uint32 >> 16) & 0xFF);\n", tab);
							fprintf(f, "%swrite[3] = (uint8)((merge_union32.value_uint32 >> 24) & 0xFF);\n", tab);
						}
						if(8 == marshal_type_size[write_type])
						{
							fprintf(f, "%swrite[0] = (uint8)(merge_union64.value_uint64 & 0xFF);\n", tab);
							fprintf(f, "%swrite[1] = (uint8)((merge_union64.value_uint64 >> 8) & 0xFF);\n", tab);
							fprintf(f, "%swrite[2] = (uint8)((merge_union64.value_uint64 >> 16) & 0xFF);\n", tab);
							fprintf(f, "%swrite[3] = (uint8)((merge_union64.value_uint64 >> 24) & 0xFF);\n", tab);
							fprintf(f, "%swrite[4] = (uint8)((merge_union64.value_uint64 >> 32) & 0xFF);\n", tab);
							fprintf(f, "%swrite[5] = (uint8)((merge_union64.value_uint64 >> 40) & 0xFF);\n", tab);
							fprintf(f, "%swrite[6] = (uint8)((merge_union64.value_uint64 >> 48) & 0xFF);\n", tab);
							fprintf(f, "%swrite[7] = (uint8)((merge_union64.value_uint64 >> 56) & 0xFF);\n", tab);
						}
					}else
						fprintf(f, "%smemcpy(write, &%s, sizeof(%s));\n", tab, write_name, marshal_code_gen_type_names[write_type]);
				}					
				fprintf(f, "%sread += sizeof(%s);\n", tab, marshal_code_gen_type_names[read_type]);
				fprintf(f, "%swrite += sizeof(%s);\n", tab, marshal_code_gen_type_names[write_type]);
				fprintf(f, "\t\t\t}\n");
			}
			fprintf(f, "\t\treturn;\n");
		}
	}
	fprintf(f, "\t}\n");
	fprintf(f, "}\n\n");
}


void marshal_code_gen_functions(FILE *f, MarshalType read_type, MarshalType write_type, boolean vector, boolean padding)
{
	char *tab = "\t";
	size_t i;
	
	fprintf(f, "void marshal_generated_%s_to_%s", marshal_code_gen_type_strings[read_type], marshal_code_gen_type_strings[write_type]);
	if(vector)
		fprintf(f, "_vector");
	if(padding)
		fprintf(f, "_padding");
	fprintf(f, "(void *read, void *write, MarshalConvertParam *param)\n");
	fprintf(f, "{\n");

	if(read_type == MARSHAL_TYPE_REAL16 || write_type == MARSHAL_TYPE_REAL16)
		fprintf(f, "\tuint16 tmp;\n");
	fprintf(f, "\t%s read_value;\n", marshal_code_gen_type_names[read_type]);
	fprintf(f, "\t%s write_value;\n", marshal_code_gen_type_names[write_type]);
	if(vector)
	{
		fprintf(f, "\t%s *end;\n", marshal_code_gen_type_names[write_type]);
		fprintf(f, "\tend = (%s *)write + param->size;\n", marshal_code_gen_type_names[write_type]);
		fprintf(f, "\twhile(end != write)\n\t{\n");
		tab = "\t\t";
	}
	if(read_type == MARSHAL_TYPE_REAL16)
	{
		fprintf(f, "%smemcpy(&tmp, read, sizeof(uint16));\n", tab);
		fprintf(f, "%sread_value = marshal_float16_to_float32(tmp);\n", tab);
	}else if(1 == marshal_type_size[read_type])
		fprintf(f, "%sread_value = *(%s *)read;\n", tab, marshal_code_gen_type_names[read_type]);
	else
		fprintf(f, "%smemcpy(&read_value, read, sizeof(%s));\n", tab, marshal_code_gen_type_names[read_type]);
	
	if(write_type >= MARSHAL_TYPE_BOOLEAN)
	{
		fprintf(f, "%swrite_value = read_value != 0;\n", tab);
	}else if(read_type >= MARSHAL_TYPE_BOOLEAN)
	{
		if(write_type >= MARSHAL_TYPE_BOUND_UINT8 && write_type <= MARSHAL_TYPE_BOUND_UINT64)
			fprintf(f, "%swrite_value = !!read_value * (~(%s)0);\n", tab, marshal_code_gen_type_names[write_type]);
		else
			fprintf(f, "%swrite_value = read_value;\n", tab);

	}else if(read_type >= MARSHAL_TYPE_BOUND_UINT8 && read_type <= MARSHAL_TYPE_BOUND_UINT64 && 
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
		fprintf(f, "%swrite_value = (%s)(read_value * %s.0);\n", tab, marshal_code_gen_type_names[write_type], marshal_code_gen_type_string_max[write_type]);
	
	}else if(read_type < MARSHAL_TYPE_REAL16 && write_type < MARSHAL_TYPE_REAL16)
	{
		if(marshal_code_gen_type_bound_max[read_type] > marshal_code_gen_type_bound_max[write_type])
		{
			fprintf(f, "%sif(read_value > (%s)%s)\n", tab, marshal_code_gen_type_names[read_type], marshal_code_gen_type_string_max[write_type]);
			fprintf(f, "%s\tread_value = (%s)%s;\n", tab, marshal_code_gen_type_names[read_type], marshal_code_gen_type_string_max[write_type]);
		}
		if(marshal_code_gen_type_bound_min[read_type] > marshal_code_gen_type_bound_min[write_type])
		{			
			fprintf(f, "%sif(read_value < -(%s)%s)\n", tab, marshal_code_gen_type_names[read_type], marshal_code_gen_type_string_min[write_type]);
			fprintf(f, "%s\tread_value = -(%s)%s;\n", tab, marshal_code_gen_type_names[read_type], marshal_code_gen_type_string_min[write_type]);
		}
		fprintf(f, "%swrite_value = (%s)read_value;\n", tab, marshal_code_gen_type_names[write_type]);
	}else 
		fprintf(f, "%swrite_value = (%s)read_value;\n", tab, marshal_code_gen_type_names[write_type]);


		
	if(write_type == MARSHAL_TYPE_REAL16)
	{
		fprintf(f, "%stmp = marshal_float32_to_float16(read_value);\n", tab);
		fprintf(f, "%smemcpy(write, &tmp, sizeof(uint16));\n", tab);
	}else if(1 == marshal_type_size[read_type])
		fprintf(f, "%s*(%s *)write = write_value;\n", tab, marshal_code_gen_type_names[write_type]);
	else
		fprintf(f, "%smemcpy(write, &write_value, sizeof(%s));\n", tab, marshal_code_gen_type_names[write_type]);
	if(vector)
	{
		fprintf(f, "%s((%s *)read)++;\n", tab, marshal_code_gen_type_names[read_type]);
		fprintf(f, "%s((%s *)write)++;\n", tab, marshal_code_gen_type_names[write_type]);
		fprintf(f, "\t}\n");
	}
	if(padding)
	{
		if(vector)
			fprintf(f, "\tmemset(&((%s *)write)[param->size], 0, param->padding);\n", marshal_code_gen_type_names[write_type]);
		else
			fprintf(f, "\tmemset(&((%s *)write)[1], 0, param->padding);\n", marshal_code_gen_type_names[write_type]);
	}
	fprintf(f, "}\n\n");
}


void marshal_code_gen_functions_copy(FILE *f, uint size, boolean vector, boolean padding)
{
	char *tab = "\t";
	uint shift, i = 1;
	
	fprintf(f, "void marshal_generated_copy_%u_bits", size * 8);
	if(vector)
		fprintf(f, "_vector");
	if(padding)
		fprintf(f, "_padding");
	fprintf(f, "(void *read, void *write, MarshalConvertParam *param)\n");
	fprintf(f, "{\n");
	if(vector)
	{
		for(shift = 0; i < size; shift++)
			i <<= 1;
		fprintf(f, "\tmemcpy(write, read, param->size << %u);\n", shift);
		if(padding)
			fprintf(f, "\tmemset(&((uint8 *)write)[param->size << %u], 0, param->padding);\n", size);
	}else
	{
		fprintf(f, "\tmemcpy(write, read, %u);\n", size);
		if(padding)
			fprintf(f, "\tmemset(&((uint8 *)write)[%u], 0, param->padding);\n", size);
	}
	fprintf(f, "}\n\n");
}




void marshal_code_gen_convert()
{
	FILE *file;
	uint i, j, k, sizes[5] = {1, 2, 4, 8};

	file = stdout;
	file = fopen("C:/Mergesource/marshal_generated_convert2.c", "w");
	fprintf(file, "#include <string.h>\n");
	fprintf(file, "#include \"forge.h\"\n");
	fprintf(file, "#define MARSHAL_INTERNAL\n");
	fprintf(file, "#include \"marshal.h\"\n");
	fprintf(file, "/* Code generated by marshal_code_gen_convert.c. Do not hand edit. */\n\n");
	
	fprintf(file, "#ifndef MARSHAL_LITTLE_ENDIAN\n\n");
	for(i = 0; i < MARSHAL_CGE_COUNT * MARSHAL_CGET_COUNT; i++)
		marshal_code_gen_switch_functions(file, i % MARSHAL_CGE_COUNT, i / MARSHAL_CGE_COUNT);
	fprintf(file, "\n#else\n\n");
	for(i = 0; i < MARSHAL_CGET_COUNT; i++)
		marshal_code_gen_switch_functions(file, MARSHAL_CGE_LITTLE_ENDIAN, i);
	fprintf(file, "\n#endif\n\n");



	if(file != stdout)
		fclose(file);
	exit(0);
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
					marshal_code_gen_functions(file, j, i, FALSE, FALSE);
					marshal_code_gen_functions(file, j, i, TRUE, FALSE);
					marshal_code_gen_functions(file, j, i, FALSE, TRUE);
					marshal_code_gen_functions(file, j, i, TRUE, TRUE);
				}
			}
		}
	}
	for(i = 0; i < 4; i++)
		for(j = 0; j < 4; j++)
			marshal_code_gen_functions_copy(file, sizes[i], j & 1, j & 2);

	for(k = 0; k < 4; k++)
	{
		fprintf(file, "void (*marshal_generated_lookup_table");
		if((k & 1))
			fprintf(file, "_vector");
		if((k & 2))
			fprintf(file, "_padding");
		fprintf(file, "[])(void *read, void *write, MarshalConvertParam *param) = {\n");

		for(i = 0; i < MARSHAL_TYPE_END_OF_NUMBERS; i++)
		{
			for(j = 0; j < 16; j++)
			{
				if(j < MARSHAL_TYPE_END_OF_NUMBERS && marshal_code_gen_type_strings[j] != NULL && marshal_code_gen_type_strings[i] != NULL)
				{					
					if(i == j)	
						fprintf(file, "\t\t\t\t\t\tmarshal_generated_copy_%u_bits", (uint)(marshal_type_size[i] * 8));
					else
						fprintf(file, "\t\t\t\t\t\tmarshal_generated_%s_to_%s", marshal_code_gen_type_strings[i], marshal_code_gen_type_strings[j]);
					if((k & 1))
						fprintf(file, "_vector");
					if((k & 2))
						fprintf(file, "_padding");
					fprintf(file, ",\n");
				}else
					fprintf(file, "\t\t\t\t\t\tNULL,\n");
			}
		}
		fprintf(file, "\t\t\t\t\t\tNULL};\n");
	}
	if(file != stdout)
		fclose(file);
	i = 0;
}
