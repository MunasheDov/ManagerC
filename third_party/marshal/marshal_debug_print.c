#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#define MARSHAL_INTERNAL
#include "marshal.h"

char *marshal_print_value(MarshalHandleHeader *h, MarshalTypeID type_id, uint8 *read, char *string_buffer)
{
	switch(type_id)
	{
		case MARSHAL_TYPE_INT8 :
		{
			int8 data;
			memcpy(&data, read, sizeof(data));
			sprintf(string_buffer, "%lli", (int64)data);
			return string_buffer;
		}
		break;
		case MARSHAL_TYPE_INT16 :
		{
			int16 data;
			memcpy(&data, read, sizeof(data));
			sprintf(string_buffer, "%lli", (int64)data);
			return string_buffer;
		}
		break;
		case MARSHAL_TYPE_INT32 :
		{
			int32 data;
			memcpy(&data, read, sizeof(data));
			sprintf(string_buffer, "%lli", (int64)data);
			return string_buffer;
		}
		break;
		case MARSHAL_TYPE_INT64 :
		{
			int64 data;
			memcpy(&data, read, sizeof(data));
			sprintf(string_buffer, "%lli", (int64)data);
			return string_buffer;
		}
		break;
		case MARSHAL_TYPE_UINT8 :
		{
			int8 data;
			memcpy(&data, read, sizeof(data));
			sprintf(string_buffer, "%llu", (uint64)data);
			return string_buffer;
		}
		break;
		case MARSHAL_TYPE_UINT16 :
		{
			int8 data;
			memcpy(&data, read, sizeof(data));
			sprintf(string_buffer, "%llu", (uint64)data);
			return string_buffer;
		}
		break;
		case MARSHAL_TYPE_UINT32 :
		{
			int8 data;
			memcpy(&data, read, sizeof(data));
			sprintf(string_buffer, "%llu", (uint64)data);
			return string_buffer;
		}
		break;
		case MARSHAL_TYPE_UINT64 :
		{
			int8 data;
			memcpy(&data, read, sizeof(data));
			sprintf(string_buffer, "%llu", (uint64)data);
			return string_buffer;
		}
		break;
		case MARSHAL_TYPE_BOUND_UINT8 :
		{
			uint8 data;
			uint64 tmp;
			memcpy(&data, read, sizeof(data));
			tmp = ((1000 * ((uint64)data)) >> 8);
			sprintf(string_buffer, "%u.%u", tmp / 10, tmp % 10);
			return string_buffer;
		}
		break;
		case MARSHAL_TYPE_BOUND_UINT16 :
		{
			uint16 data;
			uint64 tmp;
			memcpy(&data, read, sizeof(data));
			tmp = ((1000 * ((uint64)data)) >> 16);
			sprintf(string_buffer, "%u.%u", tmp / 10, tmp % 10);
			return string_buffer;
		}
		break;
		case MARSHAL_TYPE_BOUND_UINT32 :
		{
			uint32 data;
			uint64 tmp;
			memcpy(&data, read, sizeof(data));
			tmp = ((1000 * ((uint64)data)) >> 32);
			sprintf(string_buffer, "%u.%u", tmp / 10, tmp % 10);
			return string_buffer;
		}
		break;
		case MARSHAL_TYPE_BOUND_UINT64 :
		{
			uint64 data;
			uint64 tmp;
			memcpy(&data, read, sizeof(data));
			tmp = ((1000 * (((uint64)data) >> 32)) >> 32);
			sprintf(string_buffer, "%u.%u", tmp / 10, tmp % 10);
			return string_buffer;
		}
		break;
		case MARSHAL_TYPE_REAL16 :
		{
			uint16 data;
			memcpy(&data, read, sizeof(data));
			sprintf(string_buffer, "%f", marshal_float16_to_float32(data));
			return string_buffer;
		}
		break;
		case MARSHAL_TYPE_REAL32 :
		{
			float data;
			memcpy(&data, read, sizeof(data));
			sprintf(string_buffer, "%f", data);
			return string_buffer;
		}
		break;
		case MARSHAL_TYPE_REAL64 :
		{
			double data;
			memcpy(&data, read, sizeof(data));
			sprintf(string_buffer, "%f", data);
			return string_buffer;
		}
		break;
		case MARSHAL_TYPE_BOOLEAN :
		{
			if(read[0])
				return "TRUE";
			else
				return "FALSE";
		}
		break;
		case MARSHAL_TYPE_TEXT :
		{
			return read;
		}
		break;
		case MARSHAL_TYPE_POINTER_NUMBER :
		{
			uint32 data;
			memcpy(&data, read, sizeof(data));
			sprintf(string_buffer, "%llu", (int64)data);
			return string_buffer;
		}
		break;
		case MARSHAL_TYPE_ID :
		{
			return "ID";
		}
		break;
	}
}
char *marshal_print_type_name(MarshalHandleHeader *h, MarshalTypeID type_id)
{
	char *name;
	uint8 *data;
	MarshalTypeID enum_type;
	if(type_id < MARSHAL_TYPE_END_OF_KNOWN)
		return marshal_type_c_names[type_id];
	else if(MARSHAL_TYPE_IS_STRUCT(type_id))
	{
		if((data = marshal_handle_parse_struct_find(h, type_id)) != NULL)
			return &data[MARSHAL_STRUCT_NAME_OFFSET];
		else
			return "Unknown struct";
	}else if(MARSHAL_TYPE_IS_UNION(type_id))
	{
		if((data = marshal_handle_parse_union_find(h, type_id)) != NULL)
			return marshal_pack_union_unpack_name(data);
		else
			return "Unknown union";
	}else if(marshal_enum_get(h, type_id, &name, NULL, &enum_type, NULL))
		return name;
	else
		return "Unknown enum";
}



void marshal_print(MarshalHandleHeader *h, FILE *output, boolean strict_c_only)
{
	MarshalStructMember members[16], *m;
	char buffer[MARSHAL_UNIT_BUFFER_SIZE];
	char *enum_names[256], *name, *struct_comment;
	char *text_buffer, stack_buffer[256], *b;
	char string_buffer[64];
	size_t buffer_size, buffer_allocated = 256;
	MarshalMemoryLayout layout;
	int64 ivalues[256];
	uint64 uvalues[256];
	double dvalues[256];
	uint8 *data;
	MarshalStructMembersHandle member_handle;
	MarshalUnionMembersHandle union_member_handle;
	uint i, j, k, member_count, indirection;
	MarshalAllocationID allocation_id, pointer, union_member;
	size_t offset, size_of;
	MarshalTypeID id, enum_value_types;
	text_buffer = stack_buffer;
#ifdef MARSHAL_DEBUG
	marshal_handle_compute_header_signature(h);
#endif
	if(output == NULL)
		output = stdout;
	for(offset = 0; id = marshal_enum_iterator(h, &offset, &name, &member_count, enum_names, &enum_value_types);)
	{	
		if(MARSHAL_TYPE_IS_ENUM_ORDERD(id))
		{
			fprintf(output, "/* Enum %s is orderd and has id = %u */\n", name, id);
			fprintf(output, "typedef enum{\n", id);
				fprintf(output, "\t%s", enum_names[0]);
			for(i = 1; i < member_count; i++)
				fprintf(output, ",\n\t%s", enum_names[i]);
			fprintf(output, "\n}%s;\n\n", name);
		}else
		{
			fprintf(output, "/* Enum %s is unorderd and has id = %u and values of type %s*/\n", name, id, marshal_type_enum_names[enum_value_types]);
			if(enum_value_types < MARSHAL_TYPE_END_OF_INTEGERS)
			{
				if(MARSHAL_TYPE_IS_NUMBER_TYPE_SIGNED(enum_value_types))
				{
					marshal_enum_typed_get(h, id, NULL, NULL, MARSHAL_TYPE_INT64, ivalues);
					fprintf(output, "typedef enum{ /* unorderd id = %u */\n", id);
						fprintf(output, "\t%s = %lli", enum_names[0], ivalues[0]);
					for(i = 1; i < member_count; i++)
						fprintf(output, ",\n\t%s = %lli", enum_names[i], ivalues[i]);
				}else
				{
					marshal_enum_typed_get(h, id, NULL, NULL, MARSHAL_TYPE_UINT64, uvalues);
					fprintf(output, "typedef enum{ /* unorderd id = %u */\n", id);
						fprintf(output, "\t%s = %llu", enum_names[0], uvalues[0]);
					for(i = 1; i < member_count; i++)
						fprintf(output, ",\n\t%s = %llu", enum_names[i], uvalues[i]);
				}
			}else
			{
				marshal_enum_typed_get(h, id, NULL, NULL, MARSHAL_TYPE_REAL64, dvalues);
				fprintf(output, "typedef enum{ /* unorderd id = %u */\n", id);
					fprintf(output, "\t%s = %f", enum_names[0], dvalues[0]);
				for(i = 1; i < member_count; i++)
					fprintf(output, ",\n\t%s = %f", enum_names[i], dvalues[i]);			
			}
		}
		fprintf(output, "\n}%s;\n\n", name);
	}

	for(offset = 0; id = marshal_struct_iterator(h, &offset, &name, &struct_comment, &size_of, NULL, &member_count, &member_handle);)
	{
		fprintf(output, "/* Struct %s is has a size of %llu and id = %u */\n", name, (int64)size_of, id);
		fprintf(output, "typedef struct");
		if(*struct_comment != '\0')
			fprintf(output, "/* %s */", struct_comment);	
		fprintf(output, "{\n");
			

		for(i = 0; i < member_count; i++)
		{
			if((i & 15) == 0)
				marshal_struct_members(member_handle, members, 16, i);
			fprintf(output, "\t%s ", marshal_print_type_name(h, members[i & 15].type));
			fprintf(output, "%s", members[i & 15].name);
			if(members[i & 15].vector > 1)
				fprintf(output, "[%u]", members[i & 15].vector);
			if(!strict_c_only)
				if(members[i & 15].unit != 0)
					fprintf(output, " $%s", marshal_units_member_unit_to_text_return(members[i & 15].unit, buffer, TRUE, TRUE));
			if(!strict_c_only)
			{
				if(members[i & 15].has_default)
				{
					if(members[i & 15].type == MARSHAL_TYPE_TEXT)
						fprintf(output, " = \"%s\"", members[i & 15].default_value);
					if(members[i & 15].type < MARSHAL_TYPE_END_OF_NUMBERS)
					{
						MarshalConvertParam param;
						void (*convert_func)(void* read, void* write, MarshalConvertParam * param);
						int64 integer_value;
						double real_value;
						if(members[i & 15].type >= MARSHAL_TYPE_REAL16 && 
							members[i & 15].type <= MARSHAL_TYPE_REAL64)
						{
							convert_func = marshal_convert_func_simple_get(NULL, members[i & 15].type, 1, MARSHAL_TYPE_REAL64, 1, &param);
							if(members[i & 15].vector > 1)
							{
								convert_func(&members[i & 15].default_value, &real_value, &param);
								fprintf(output, " = {%f", real_value);
								for(j = 1; j < members[i & 15].vector; j++)
								{
									convert_func(&((uint8 *)&members[i & 15].default_value)[j << marshal_type_shift[members[i & 15].type]], &real_value, &param);
									fprintf(output, ", %f", real_value);
								}
								fprintf(output, "}");
							}else
							{
								convert_func(&members[i & 15].default_value, &real_value, &param);
								fprintf(output, " = %f", real_value);
							}
						}else
						{
							convert_func = marshal_convert_func_simple_get(NULL, members[i & 15].type, 1, MARSHAL_TYPE_INT64, 1, &param);
							if(members[i & 15].vector > 1)
							{
								convert_func(&members[i & 15].default_value, &integer_value, &param);
								fprintf(output, " = {%lli", integer_value);
								for(j = 1; j < members[i & 15].vector; j++)
								{
									convert_func(&((uint8 *)&members[i & 15].default_value)[j << marshal_type_shift[members[i & 15].type]], &integer_value, &param);
									fprintf(output, ", %lli", integer_value);
								}
								fprintf(output, "}");
							}else
							{
								convert_func(&members[i & 15].default_value, &integer_value, &param);
								fprintf(output, " = %lli", integer_value);
							}
						}
					}
				}

			}
			fprintf(output, ";");
			if(members[i & 15].comment != NULL && members[i & 15].comment[0] != 0)
				fprintf(output, " /* %s */", members[i & 15].comment);						
			fprintf(output, "\n");
		}
		fprintf(output, "}%s;\n\n", name);
	}

	for(offset = 0; union_member_handle = marshal_union_iterator(h, &offset, &name, &id, &member_count);)
	{
		fprintf(output, "/* Union %s is has id = %u */\n", name, id);
		fprintf(output, "typedef union{\n");
		for(i = 0; i < member_count; i++)
		{
			marshal_union_get_members(union_member_handle, i, 1, &union_member);
			if(union_member == MARSHAL_TYPE_POINTER_NUMBER)
				fprintf(output, "\tvoid *number;\n");
			else if(union_member == MARSHAL_TYPE_POINTER_TEXT)
				fprintf(output, "\tchar *text;\n");
			else
			{			
				b = marshal_print_type_name(h, union_member);
				fprintf(output, "\t%s %s_member;\n", b, b);
			}
		}
		fprintf(output, "}%s;\n\n", name);
	}
	if(!strict_c_only)
	{
		for(offset = 0; (allocation_id = marshal_allocation_iterator(h, &offset, &size_of, &id)) != MARSHAL_ALLOCATION_NULL;)
		{
			size_t size, type_of_size;
			type_of_size = marshal_type_sizeof(h, id);
			{
				uint8 *data;
				data = marshal_allocation_get(h, allocation_id, &size, NULL, NULL, NULL);
			/*	if(data != NULL)
				{
					printf("\n");
					for(j = 0; j < size; j++)
						printf("%u ", (uint)data[j]);
					printf("\n");
				}*/
			}
			size = 0;	
			if(type_of_size != 0)
				size = (int64)size_of / marshal_type_sizeof(h, id);
			fprintf(output, "%s ", marshal_print_type_name(h, id));
			if(size_of == 0)
				fprintf(output, "allocation_%u[0] = {", allocation_id);
			else
				fprintf(output, "allocation_%u[%lli] = {", allocation_id, (int64)size);
			data = marshal_allocation_get(h, allocation_id, &size_of, &id, NULL, NULL);
			if(id < MARSHAL_TYPE_END_OF_KNOWN || MARSHAL_TYPE_IS_ENUM(id))
			{				
				buffer_size = marshal_convert_text_length(h, data, size, id);
				if(buffer_size > buffer_allocated)
				{
					if(buffer_allocated != 256)
						free(text_buffer);
					buffer_allocated = buffer_size * 2 + 4096;
					text_buffer = malloc(buffer_allocated);
				}
				if(text_buffer != NULL)
				{
					marshal_convert_text(text_buffer, buffer_size, h, data, size, id);
					fprintf(output, "%s", text_buffer);
				}else
					fprintf(output, "<OUT OF MEMORY>");		
				fprintf(output, "};\n");
			}else if(MARSHAL_TYPE_IS_STRUCT(id))
			{					
				fprintf(output, "\n");
				marshal_struct_get(h, id, NULL, NULL, NULL, NULL, &member_count, &member_handle);

				for(k = 0; k < size; k++)
				{
					for(j = 0; j < member_count; j++)
					{
						if((j & 15) == 0)
							marshal_struct_members(member_handle, members, 16, j);
						m = &members[(j & 15)];
						if(MARSHAL_TYPE_IS_POINTER(m->type))
						{
							pointer = marshal_pointer_index_get(h, allocation_id, k, m->name, NULL);
							if(pointer == MARSHAL_ALLOCATION_NULL)
								fprintf(output, "\t*%s = MARSHAL_ALLOCATION_NULL\n", m->name);
							else
								fprintf(output, "\t*%s = allocation_%u\n", m->name, pointer);
						}else
						{
							if(m->type == MARSHAL_TYPE_TEXT)
								fprintf(output, "\t%s = \"%s\"\n", m->name, marshal_text_index_get_buffer(h, allocation_id, k, m->name, "", string_buffer, NULL));
							else if(m->vector > 1)
							{
								fprintf(output, "\t%s = {", m->name);
								b = marshal_member_access_allocate_text(h, m->name, allocation_id, k, NULL, NULL);
								if(b != NULL)
								{
									fprintf(output, "%s", b);
									free(b);
								}
								fprintf(output, "};\n");
							}else	
								fprintf(output, "\t%s = %s\n", m->name, marshal_text_index_get_buffer(h, allocation_id, k, m->name, "", string_buffer, NULL));
						}
					}
					if(k + 1 != size)
						fprintf(output, ",\n");

				}
				fprintf(output, "};\n");
			}else 
				fprintf(output, "UNKNOWN CONTENT};\n");
		}
	}
	if(buffer_allocated != 256)
		free(text_buffer);
}