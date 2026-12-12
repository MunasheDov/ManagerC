
#include <string.h>
#include "forge.h"
#define MARSHAL_INTERNAL
#include "marshal.h"
#include "marshal_transform_internal.h"


#define MARSHAL_PARSER_LAYOUT_SIZE_TYPE MARSHAL_PARSER_LAYOUT_SIZE_COMPUTE + 1

#define MARSHAL_LAYOUT_MEMBER_HEADER_BIT_SIZE 0x0 // up to 3 levels of indirection
#define MARSHAL_LAYOUT_MEMBER_HEADER_BIT_INDIRECTION 0x2
#define MARSHAL_LAYOUT_MEMBER_HEADER_BIT_INDIRECTION_EXPRESSIONS 0x3
#define MARSHAL_LAYOUT_MEMBER_HEADER_BIT_EXPRESSION 0x4
#define MARSHAL_LAYOUT_MEMBER_HEADER_BIT_VECTOR 0x5
#define MARSHAL_LAYOUT_MEMBER_HEADER_BIT_IDENTIFYER_OUTSIDE 0x6


uint marshal_parser_layout_pack_compute(uint8 *buffer, int32 offset, uint32 read_type, boolean add, boolean multiply, boolean floating_point, boolean x, void *values)
{
	uint8 *b, header;
	int16 i16;
	int8 i8;
	char *add_string[2] = {"-", "+"};
	char *mult_string[2] = {"/", "*"};

	b = &buffer[1];
	if(floating_point)
	{
		header = MARSHAL_PCT_DOUBLE_COMPUTE;
		header |= (!!(multiply && (*(double *)values != 1.0))) << 3;
		header |= (!!(!multiply && (*(double *)values != 1.0))) << 4;
		header |= (!!(add && (((double *)values)[1] != 0.0))) << 5;
		header |= (!!(!add && (((double *)values)[1] != 0.0))) << 6;
	}else
	{
		if(read_type != ~0)
		{
			header = MARSHAL_PCT_MEMBER_DEPENDENT;	
			b[0] = read_type & 0xF;
			if(offset == 0)
				*b++ |= 0 << 6;
			else if(offset == 4)
				*b++ |= 1 << 6;
			else if(offset == 8)
				*b++ |= 2 << 6;
			else if(offset == 16)
				*b++ |= 3 << 6;
			else
			{
				if(offset < 128 && offset >= -128)
				{
					*b++ |= 1 << 4;
					i8 = (int8)offset;
					memcpy(b, &i8, sizeof(i8));
					b++;
				}else if(offset < 32767 && offset >= -32768)
				{
					*b++ |= 2 << 4;
					i16 = (uint16)offset;
					memcpy(b, &i16, sizeof(i16));
					b += sizeof(i16);
				}
				else
				{
					*b++ |= 3 << 4;
					memcpy(b, &offset, sizeof(offset));
					b += sizeof(offset);
				}
			}
		}else
		{
			if(x)
				header = MARSHAL_PCT_INTEGER_COMPUTE;
			else
				header = MARSHAL_PCT_FIXED_INTEGER;
		}
		if(values != NULL)
		{
			header |= (!!(multiply && (*(int64 *)values != 1))) << 3;
			header |= (!!(!multiply && (*(int64 *)values != 1))) << 4;
			header |= (!!(add && (((int64 *)values)[1] != 0))) << 5;
			header |= (!!(!add && (((int64 *)values)[1] != 0))) << 6;
		}
	}
	*buffer = header;
	if(header & ((1 << 3) | (1 << 4)))
	{
		memcpy(b, values, sizeof(int64));
		b += sizeof(int64);
	}
	if(header & ((1 << 5) | (1 << 6)))
	{
		memcpy(b, &((int64 *)values)[1], sizeof(int64));
		b += sizeof(int64);
	}
	return b - buffer;
}

uint marshal_parser_layout_pack_compute_const(uint8 *buffer, uint64 const_value)
{
	uint64 values[2] = {1, 0};
	values[0] = const_value;
	return marshal_parser_layout_pack_compute(buffer, 0, 0xFFFFFFFF, TRUE, TRUE, FALSE, FALSE, values);
}



void marshal_parser_layout_pack_member_add_dimention(uint8 *buffer, uint32 offset, uint32 read_type, boolean add, boolean multiply, boolean floating_point, void *values)
{
	uint dimensions, start = 2;
	dimensions = (buffer[1] >> 8) & 0xFF;
	if(MARSHAL_TYPE_IS_UNION((buffer[1] >> 16)))
		start += MARSHAL_PARSER_LAYOUT_SIZE_COMPUTE;
	marshal_parser_layout_pack_compute(&buffer[start + dimensions * MARSHAL_PARSER_LAYOUT_SIZE_COMPUTE], offset, read_type, add, multiply, floating_point, FALSE, values);
	dimensions++;
	buffer[1] = (buffer[1] & 0xFFFF00FF) | (dimensions << 8);
}

uint8 *marshal_parser_layout_type_find(uint8 *buffer, MarshalTypeID type)
{
	uint16 u16;
	while(TRUE)
	{
		memcpy(&u16, &buffer[sizeof(uint16)], sizeof(uint16));
		if(type == u16)
			return buffer;
		memcpy(&u16, buffer, sizeof(uint16));
		buffer += u16;
	}
	return NULL;
}


uint marshal_parser_layout_create_compute_unpack(uint8 *layout_instructions, MarshalParserLayoutCompute *compute)
{
	uint8 header, read, *start;
	uint look_up_table[4] = {0, 4, 8, 16};
	uint output = 1;
	int16 i16;
	int32 i32;
	double d;
	int64 i;

	start = layout_instructions;
	header = *layout_instructions;
	compute->type = (header & 7);
	layout_instructions++;
	if(compute->type == MARSHAL_PCT_DISABLED)
		return 1;

	if((header & 7) == MARSHAL_PCT_MEMBER_DEPENDENT)
	{
		read = *layout_instructions++;
		compute->read_type = read & 0xF;
		switch((read >> 4) & 0x3)
		{
			case 0:
				compute->read_offset = look_up_table[(read >> 6) & 0x3];
			break;
			case 1:
				compute->read_offset = *(char *)layout_instructions;
				layout_instructions++;
			break;
			case 2:
				memcpy(&i16, layout_instructions, sizeof(i16));
				layout_instructions += sizeof(i16);
				compute->read_offset = i16;
			break;
			case 3:
				memcpy(&i32, layout_instructions, sizeof(i32));
				layout_instructions += sizeof(i32);
				compute->read_offset = i32;
			break;
		}
	}

	compute->mult = !!((header >> 3) & 0x1);
	compute->divide = !!((header >> 4) & 0x1);
	if(header & ((1 << 3) | (1 << 4)))
	{
		if((header & 7) == MARSHAL_PCT_DOUBLE_COMPUTE)
		{
			memcpy(&d, layout_instructions, sizeof(double));
			compute->values.real[0] = d;
			layout_instructions += sizeof(double);
		} else
		{
			memcpy(&i, layout_instructions, sizeof(int64));
			compute->values.integer[0] = i;
			layout_instructions += sizeof(int64);
		}
		output += 2;
	}

	compute->add = !!((header >> 5) & 0x1);
	compute->subtract = !!((header >> 6) & 0x1);
	if(header & ((1 << 5) | (1 << 6)))
	{
		if((header & 7) == MARSHAL_PCT_DOUBLE_COMPUTE)
		{
			memcpy(&d, layout_instructions, sizeof(double));
			compute->values.real[1] = d;
			layout_instructions += sizeof(double);
		} else
		{
			memcpy(&i, layout_instructions, sizeof(int64));
			compute->values.integer[1] = i;
			layout_instructions += sizeof(int64);
		}
	}
	return layout_instructions - start;
}



uint8 *marshal_parser_layout_header_unpack(uint8 *layout_instructions, MarshalParserLayoutStructHeader *output)
{
	uint8 *start, *end, read;
	uint i = 0, j, k, indirection_count;
	char text_buffer[64], *t;
	boolean is_struct;
	uint8 u8;
	uint16 u16, header;
	uint32 u32;
	MarshalTypeID type_id;
	start = layout_instructions;
	memcpy(&u16, layout_instructions, sizeof(u16));
	output->structure_size = u16;
	layout_instructions += sizeof(u16);
	memcpy(&u16, layout_instructions, sizeof(u16));
	layout_instructions += sizeof(u16);
	output->type = u16;
	u8 = *layout_instructions++;
	output->alignment = (size_t)(1 << ((size_t)u8 & 0x3));
	if(u8 & 4)
		layout_instructions += marshal_parser_layout_create_compute_unpack(layout_instructions, &output->identifyer_inside);
	else
		output->identifyer_inside.type = MARSHAL_PCT_DISABLED;
	layout_instructions += marshal_parser_layout_create_compute_unpack(layout_instructions, &output->size);
	output->init_instructions = layout_instructions;
	read = *layout_instructions;
	if(read == 0)
	{
		output->init_instructions = NULL;
		layout_instructions++;
	}else
		layout_instructions += marshal_transform_compiler_memory_size(layout_instructions);
	return layout_instructions;
}


/*
	size_t offset;
	size_t alignment;
	size_t structure_size;
	MarshalParserLayoutCompute size;
	MarshalParserLayoutCompute identifyer;
	uint8 *init_instructions;
	MarshalTypeID type;
	boolean has_identyfyer;
*/

uint8 *marshal_parser_layout_member_unpack(uint8 *layout_instructions, MarshalParserLayoutStructMember *output, uint skip)
{
	uint16 u16;
	uint32 u32;
	uint8 *end, header;
	uint i, j;
	for(i = 0; i < skip; i++)
	{
		memcpy(&u16, layout_instructions, sizeof(u16));
		layout_instructions += u16;
	}
	memcpy(&u16, layout_instructions, sizeof(u16));
	end = layout_instructions + u16;

	layout_instructions += sizeof(uint16); // skip size;
	memcpy(&u16, layout_instructions, sizeof(u16));
	output->type = u16;
	layout_instructions += sizeof(u16);
	header = *layout_instructions++;
	output->indirection_count = (header >> MARSHAL_LAYOUT_MEMBER_HEADER_BIT_INDIRECTION) & 1;

	switch((header >> MARSHAL_LAYOUT_MEMBER_HEADER_BIT_SIZE) & 0x3)
	{
		case 0:
			output->offset = 0;
		break;
		case 1:
			output->offset = (uint32)*layout_instructions++;
		break;
		case 2:
			memcpy(&u16, layout_instructions, sizeof(u16));
			layout_instructions += sizeof(u16);
			output->offset = (uint32)u16;
		break;
		case 3:
			memcpy(&output->offset, layout_instructions, sizeof(uint32));
			layout_instructions += sizeof(uint32);
		break;
	}

	if((header >> MARSHAL_LAYOUT_MEMBER_HEADER_BIT_EXPRESSION) & 0x1)
		layout_instructions += marshal_parser_layout_create_compute_unpack(layout_instructions, &output->expression);
	else
		output->expression.type = MARSHAL_PCT_DISABLED;
	if((header >> MARSHAL_LAYOUT_MEMBER_HEADER_BIT_VECTOR) & 0x1)
		layout_instructions += marshal_parser_layout_create_compute_unpack(layout_instructions, &output->vector);
/*	else
	{
		output->vector.type = MARSHAL_PCT_FIXED_INTEGER;
		output->vector.values.integer[0] = 1;
		output->vector.values.integer[1] = 1;
	}*/

	output->dimentions = 0;
	i = 0;
	if((header >> MARSHAL_LAYOUT_MEMBER_HEADER_BIT_INDIRECTION_EXPRESSIONS) & 0x1)
	{
		output->dimentions = (uint)*layout_instructions++;
		for(i = 0; i < output->dimentions; i++)
			layout_instructions += marshal_parser_layout_create_compute_unpack(layout_instructions, &output->indirection_expression[i]);
	}
	for(; i < 8; i++)
		output->indirection_expression[i].type = MARSHAL_PCT_DISABLED;

	if((header >> MARSHAL_LAYOUT_MEMBER_HEADER_BIT_IDENTIFYER_OUTSIDE) & 0x1)
		layout_instructions += marshal_parser_layout_create_compute_unpack(layout_instructions, &output->identifyer_outside);
	else
		output->identifyer_outside.type = MARSHAL_PCT_DISABLED;

	if(end != layout_instructions)
	{
		memcpy(&output->member_identifier_id, layout_instructions, sizeof(int64));
		layout_instructions += sizeof(int64);
	}else
		output->member_identifier_id = ~0;
	if(end != layout_instructions)
		layout_instructions += 0;
	return layout_instructions;
}


uint32 *marshal_parser_layout_member_find(uint32 *buffer, uint member_id)
{
	uint i, offset, size, add;
	size = (buffer[0] >> 12) - MARSHAL_PARSER_LAYOUT_SIZE_TYPE;
	buffer = &buffer[MARSHAL_PARSER_LAYOUT_SIZE_TYPE];
	for(offset = i = 0; i < member_id; i++)
	{
		if(offset >= size)
			return NULL;
		add = 0;
		if(MARSHAL_TYPE_IS_UNION((buffer[1] >> 16)))
			add++;
		add += (buffer[1] >> 8) & 0xFF; /* dimensions */
		offset += 2 + add * MARSHAL_PARSER_LAYOUT_SIZE_COMPUTE;
	}
	return &buffer[offset];
}




boolean marshal_parser_compare_name(char *null_terminated_string, char *token_terminated_string)
{
	char *t;
	t = token_terminated_string;
	uint i;
	for(i = 0; ((*token_terminated_string >= 'A' && *token_terminated_string <= 'Z') || (*token_terminated_string >= 'a' && *token_terminated_string <= 'z') || (*token_terminated_string >= '0' && *token_terminated_string <= '9') || *token_terminated_string == '_'); token_terminated_string++) 
		if(*null_terminated_string++ != *token_terminated_string)
			return FALSE;
	return *null_terminated_string == '\0';
}

typedef struct{
	size_t size_of;
	size_t alignment;
}MarshalSizeAlignment;

MarshalSizeAlignment marshal_parser_layout_create_member_sizeof(MarshalParserMember *member, MarshalParserType *types, uint type_count)
{
	MarshalSizeAlignment output;

	uint j;
	if(member->indirection_expressions != NULL)
	{
		output.size_of = sizeof(void *);
		output.alignment = sizeof(void *) - 1;
	}else if(member->type < MARSHAL_TYPE_END_OF_KNOWN)
	{
		output.size_of = marshal_type_size[member->type];
		output.alignment = marshal_type_alignment_minus_one[member->type];
	}else if(MARSHAL_TYPE_IS_ENUM(member->type))
	{
		output.size_of = sizeof(int);
		output.alignment = sizeof(int) - 1;
	}else 
	{
		for(j = 0; j < type_count && types[j].shared.member.type_id != member->type; j++);
		if(j == type_count)
		{
			printf("Marshal Error Type is undefined\n");
			output.size_of = 0;
			output.alignment = 0;
			return output;
		}
		output.size_of = types[j].shared.member.size;
		output.alignment = types[j].shared.member.alignment;
	}
	if(member->vector.expression == NULL)
		output.size_of *= member->vector.value;
	return output;
}
/*
MarshalSizeAlignment marshal_parser_layout_sizeof(MarshalParserMember *member, uint member_count, MarshalParserType *types, uint type_count, MarshalTypeID id)
{

	MarshalSizeAlignment sum;
	uint64 valuse[2] = {1, 1}, identifyer = 0, value;
	double d;
	MarshalSizeAlignment output;
	uint i, j;
	sum.alignment = 1;
	sum.size_of = 0;
	if(MARSHAL_TYPE_IS_STRUCT(id))
	{
		for(i = 0; i < member_count; i++)
		{
			output = marshal_parser_layout_create_member_sizeof(&member[i], types, type_count);
			sum.alignment |= output.alignment;
			sum.size_of = MARSHAL_ALIGN_TO_MINUS_ONE(sum.size_of, output.alignment);
			member[i].param.struct_offset = sum.size_of;
			if(member[i].vector.expression == NULL)
				sum.size_of += output.size_of;
		}
	}else
	{
		for(i = 0; i < member_count; i++)
		{
			output = marshal_parser_layout_create_member_sizeof(&member[i], types, type_count);
			sum.alignment |= output.alignment;
			if(sum.size_of < output.size_of)
				sum.size_of = output.size_of;
			if(member[i].id != NULL && marshal_expression_parser_const(member[i].id, types, type_count, &value, &d, TRUE))
				identifyer = value;
			member[i].param.union_identifyer = identifyer++;
		}
	}
	printf("sizeof %u alignment %u\n", (uint)sum.size_of, (uint)sum.alignment);
	sum.size_of = MARSHAL_ALIGN_TO_MINUS_ONE(sum.size_of, sum.alignment);
	for(i = 0; i < type_count; i++)
	{
		if(types[i].shared.member.type_id == id)
		{
			types[i].shared.member.alignment = sum.alignment;
			types[i].shared.member.size = sum.size_of;
			return sum;
		}
	}
	return sum;
}
*/


uint marshal_parser_layout_create_compute_print(uint8 *layout_instructions, uint64 *size)
{
	char *type_names[] = {"MARSHAL_PCT_DISABLED",
							"MARSHAL_PCT_FIXED_INTEGER",
							"MARSHAL_PCT_MEMBER_DEPENDENT",
							"MARSHAL_PCT_INTEGER_COMPUTE",
							"MARSHAL_PCT_DOUBLE_COMPUTE"};
	uint8 header, read, *start;	
	uint look_up_table[4] = {0, 4, 8, 16};
	uint output = 1;
	uint16 u16;
	uint32 u32;
	double d;
	int64 i;

	printf("\tCompute: \n");
	start = layout_instructions;
	header = *layout_instructions;
	printf("\t\tType: %s\n", type_names[header & 7]);
	layout_instructions++;
	if((header & 7) == 0)
		return 1;

	if((header & 7) == MARSHAL_PCT_MEMBER_DEPENDENT)
	{
		read = *layout_instructions++;
		printf("\t\tRead type: %u\n", (uint)(read & 0xF));
		switch((read >> 4) & 0x3)
		{
			case 0 :
				printf("\t\toffset %u (2 bits)\n", look_up_table[(read >> 6) & 0x3]);
			break;
			case 1 :
				printf("\t\toffset %u (8 bits)\n", *layout_instructions);
				layout_instructions++;
			break;
			case 2 :
				memcpy(&u16, layout_instructions, sizeof(u16));
				layout_instructions += sizeof(u16);
				printf("\t\toffset %u (16 bits)\n", (uint32)u16);
			break;
			case 3 :
				memcpy(&u32, layout_instructions, sizeof(u32));
				layout_instructions += sizeof(u32);
				printf("\t\toffset %u (16 bits)\n", (uint32)u32);
			break;
		}
	}

	if((header >> 3) & 0x1)
		printf("\t\tMult ");
	if((header >> 4) & 0x1)
		printf("\t\tDivide ");
	if(header & ((1 << 3) | (1 << 4)))
	{
		if((header & 4) == MARSHAL_PCT_DOUBLE_COMPUTE)
		{
			memcpy(&d, layout_instructions, sizeof(double));
			printf(" %f\n", d);
			layout_instructions += sizeof(double);
		}else
		{
			memcpy(&i, layout_instructions, sizeof(int64));
			printf(" %lli\n", i);
			layout_instructions += sizeof(int64);
		}
		output += 2;
	}

	if((header >> 5) & 0x1)
		printf("\t\tAdd");
	if((header >> 6) & 0x1)
		printf("\t\tSubtract");
	if(header & ((1 << 5) | (1 << 6)))
	{
		if((header & 7) == MARSHAL_PCT_DOUBLE_COMPUTE)
		{
			memcpy(&d, layout_instructions, sizeof(double));
			printf(" %f\n", d);
			layout_instructions += sizeof(double);
		}else
		{
			memcpy(&i, layout_instructions, sizeof(int64));
			if(size != NULL)
				*size = i;
			printf(" %lli\n", i);
			layout_instructions += sizeof(int64);
		}
	}
	return layout_instructions - start;
}

void marshal_parser_layout_print(uint8 *layout_instructions, MarshalParserMember *member)
{
	uint8 *start, *end, read;
	uint i = 0, j, k, indirection_count; 
	char text_buffer[64], *t;
	boolean is_struct;
	uint8 u8, header;
	uint16 u16;
	uint32 u32;
	int64 i64;
	uint64 structure_size = 0;
	MarshalTypeID type_id, structure_id;
	char *block_name[2] = {"Union", "Struct"};
	char *block_value[2] = {"Identifyer", "Offset"};
	printf("Layout:\n");
	start = layout_instructions;
	memcpy(&u16, layout_instructions, sizeof(u16));
	end = layout_instructions + u16;
	layout_instructions += sizeof(u16);
	memcpy(&u16, layout_instructions, sizeof(u16));
	layout_instructions += sizeof(u16);
	is_struct = MARSHAL_TYPE_IS_STRUCT(u16);
	printf("\ttype %s: %u\n", block_name[is_struct], (uint)u16);
	u8 = *layout_instructions++;

	printf("\tAlignment: %u\n", 1 << (u8 & 0x3));
	if(u8 & 4)
	{
		printf("\tInternal identifyer position :\n");
		layout_instructions += marshal_parser_layout_create_compute_print(layout_instructions, &structure_size);
	}
	printf("\tSizeof :\n");
	layout_instructions += marshal_parser_layout_create_compute_print(layout_instructions, &structure_size);
	read = *layout_instructions++;
	if(read != 0)
	{
		printf("\tStruct initializations :\n");
		switch(*layout_instructions++)
		{
			case 0 :
				for(i = 0; i < read; i++)
				{
					printf("\t\tOffset %u\n", (uint)layout_instructions[0]);
					layout_instructions++;
					printf("\t\Size %u\n", (uint)layout_instructions[0] + 1);
					f_print_raw(&layout_instructions[1], (uint)layout_instructions[0] + 1);
					layout_instructions += layout_instructions[0] + 2;			
				}
			break;
			case 1 :
				for(i = 0; i < read; i++)
				{
					memcpy(&u16, layout_instructions, sizeof(u16));
					printf("\t\tOffset %u\n", (uint)u16);
					layout_instructions += sizeof(u16);
					printf("\t\tSize %u\n", (uint)layout_instructions[0] + 1);
					f_print_raw(&layout_instructions[1], (uint)layout_instructions[0] + 1);
					layout_instructions += layout_instructions[0] + 2;		
				}
			break;
			case 2 :
				for(i = 0; i < read; i++)
				{
					memcpy(&u32, layout_instructions, sizeof(u32));
					printf("\t\tOffset %u\n", (uint)u32);
					layout_instructions += sizeof(u32);
					printf("\t\tSize %u\n", (uint)layout_instructions[0] + 1);
					f_print_raw(&layout_instructions[1], (uint)layout_instructions[0] + 1);
					layout_instructions += layout_instructions[0] + 2;			
				}
			break;
		}
	}

	i = 0;
	while(layout_instructions < end)
	{
		printf("start at %u\n", (uint)(layout_instructions - start));

		memcpy(&u16, layout_instructions, sizeof(u16));
		layout_instructions += sizeof(u16);
		printf("\tinstructtion count: %u\n", (uint)u16);

		if(member != NULL)
		{
			t = member[i].name;
			MARSHAL_SKIP_NAME(t);
			j = t - member[i].name;	
			if(j > 64 - 1)
				j = 64 - 1;
			memcpy(text_buffer, member[i].name, j);
			text_buffer[j] = '\0';
			printf("\tmember %u %s\n", i, text_buffer);
			i++;
		}else
			printf("\tmember %u\n", i++);
		memcpy(&u16, layout_instructions, sizeof(u16));
		layout_instructions += sizeof(u16);
		printf("\t\tOriginalType %u\n", (uint)u16);
		header = *layout_instructions++;

		indirection_count = (header >> MARSHAL_LAYOUT_MEMBER_HEADER_BIT_INDIRECTION) & 1;
		printf("\t\tindirection_count %u\n", indirection_count);

		switch((header >> MARSHAL_LAYOUT_MEMBER_HEADER_BIT_SIZE) & 0x3) // Identifyer if Union members
		{
			case 0 :
				printf("\t\t%s 0 (0 bits)\n", block_value[is_struct]);
			break;
			case 1 :
				printf("\t\t%s %u (8 bits)\n", block_value[is_struct], (uint)*layout_instructions++);
			break;
			case 2 :
				memcpy(&u16, layout_instructions, sizeof(u16));
				layout_instructions += sizeof(u16);
				printf("\t\t%s %u (16 bits)\n", block_value[is_struct], (uint)u16);
			break;
			case 3 :
				memcpy(&u32, layout_instructions, sizeof(u32));
				layout_instructions += sizeof(u32);
				printf("\t\t%s %u (32 bits)\n", block_value[is_struct], (uint)u32);
			break;
		}
		if((header >> MARSHAL_LAYOUT_MEMBER_HEADER_BIT_EXPRESSION) & 1)
		{
			printf("\t\tExpression:\n");
			layout_instructions += marshal_parser_layout_create_compute_print(layout_instructions, NULL);
		}
		if((header >> MARSHAL_LAYOUT_MEMBER_HEADER_BIT_INDIRECTION_EXPRESSIONS) & 1)
		{
			read = *layout_instructions++;
			printf("\t\tindirection expression dimentions: %u\n", read);
			for(j = 0; j < read; j++)
				layout_instructions += marshal_parser_layout_create_compute_print(layout_instructions, NULL);
		}
		if((header >> MARSHAL_LAYOUT_MEMBER_HEADER_BIT_VECTOR) & 1)
		{
			printf("\t\tVector:\n");
			layout_instructions += marshal_parser_layout_create_compute_print(layout_instructions, NULL);
		}
		if((header >> MARSHAL_LAYOUT_MEMBER_HEADER_BIT_IDENTIFYER_OUTSIDE) & 1)
		{
			printf("\t\tOutside identifyer:\n");
			layout_instructions += marshal_parser_layout_create_compute_print(layout_instructions, NULL);
		}
		if(!is_struct)
		{
			memcpy(&i64, layout_instructions, sizeof(i64));
			printf("\t\tUnion Member Identifyer id %lli\n", i64);
			layout_instructions += sizeof(i64);
		}
	}
	if(layout_instructions < end || layout_instructions > end)
		printf("Marshal Error: compute header length does not match actiual length in layout compute.\n");

}



void marshal_parser_layout_create_exclude_expression(MarshalParserMember *member, uint member_count, char *expression)
{
	uint i, j, k, identifyer = ~0, braket;
	char *s, *start, buffer[MARSHAL_LIMIT_NAME_SIZE_MAX];
	braket = 1;
	for(s = expression; *s != '\0' && *s != ';'; s++)
	{
		if(*s == ']')
			braket--;
		if(*s == '[')
			braket++;
		if(braket && ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z')))
		{
			start = s;
			MARSHAL_SKIP_NAME(s);
			if(s - start < MARSHAL_LIMIT_NAME_SIZE_MAX)
			{
				memcpy(buffer, start, s - start);
				buffer[s - start] = '\0';
				for(k = 0; k < member_count; k++)
				{
					if(marshal_parser_compare_name(buffer, member[k].name))
					{
						member[k].included = MARSHAL_PMI_IGNORE;
						break;
					}
				}
				s--;
			}
		}
	}
}


uint marshal_parser_layout_create_exclude(MarshalParserMember *member, uint member_count, MarshalTypeID id)
{
	uint i, j, k, identifyer = ~0, braket;
	char *s, *start, buffer[MARSHAL_LIMIT_NAME_SIZE_MAX];

	for(i = 0; i < member_count; i++)
	{
		if(marshal_parser_compare_name("protect", member[i].name))
		{
			member[i].included = MARSHAL_PMI_PROTECT;
			if(member[i].default_value != NULL)
				member[i].included = MARSHAL_PMI_SET;
		}
	}
	for(i = 0; i < member_count; i++)
	{
		if(member[i].included == MARSHAL_PMI_INCLUDE)
		{
			if(member[i].indirection_expressions != NULL && member[i].indirection_expressions[0] == '[')
				marshal_parser_layout_create_exclude_expression(member, member_count, &member[i].indirection_expressions[1]);
			if(MARSHAL_TYPE_IS_UNION(member[i].type) && member[i].id != NULL)
				marshal_parser_layout_create_exclude_expression(member, member_count, member[i].id);
		}
	}
	return identifyer;
}

size_t marshal_parser_layout_create_struct_identifyer(uint8 *buffer, MarshalParserMember *member, MarshalParserType *types, uint type_count)
{
	int64 value;
	double dummy;
	int32 offset;
	uint i;
	for(i = 1; i < member->member_count; i++)
	{
		if(marshal_parser_compare_name("identifyer", member[i].name))
		{
			uint64 values[2] = {1, 0};
			types[type_count].shared.member.identifyer_type = member[i].type;
			types[type_count].shared.member.identifyer_offset = member[i].param.struct_offset;
			member[i].included = MARSHAL_PMI_SET;
			return marshal_parser_layout_pack_compute(buffer, types[type_count].shared.member.identifyer_offset, member[i].type, TRUE, TRUE, FALSE, FALSE, values);
		}
	}
	types[type_count].shared.member.identifyer_type = ~0;
	types[type_count].shared.member.identifyer_offset = 0;
	return 0;
}

uint marshal_parser_layout_create_union_identifyer_outside_dont_use(uint8 * instructions, MarshalParserMember *members, uint start, MarshalParserType *types, uint type_count)
{
	uint64 values[2] = {1, 0};
	MarshalTypeID type_id;
	size_t offset;
	uint i, container;
	char *n, buffer[MARSHAL_LIMIT_NAME_SIZE_MAX];

	if(members[start].id != NULL)
	{
		n = members[start].id;
		MARSHAL_SKIP_NAME(n);
		i = n - members[start].id;
		if(n - members[start].id < MARSHAL_LIMIT_NAME_SIZE_MAX - 1)
		{
			memcpy(buffer, members[start].id, i);
			buffer[i] = '\0';

			container = 0;
			for(i = 0; i < start; i++);
				if(members[i].member_count + i > start)
					container = 1;


			for(i = 0; i < members[container].member_count; i++)
			{
				MARSHAL_SKIP_NAME(members[start].id);
				if(marshal_parser_compare_name("identifyer", members[i].name))
				{
					if(members[i].type < MARSHAL_TYPE_END_OF_INTEGERS)
					{
						return marshal_parser_layout_pack_compute(instructions, members[i].param.struct_offset, members[i].type, FALSE, FALSE, FALSE, FALSE, values);
					}
				}			
			}
		}		
	}
	return 0;
}

extern void marshal_parser_print(char *text);

boolean marshal_parser_layout_find_offset(MarshalParserMember *members, uint start, char *name, MarshalParserType *types, uint type_count, int *output_offset, MarshalTypeID *output_type)
{
	MarshalTypeID type_id;
	int offset;
	size_t name_length;
	uint i, pos;
	char *t, name_buffer[64];
	pos = start;
	if(name == NULL)
		return FALSE;
	t = name;
	MARSHAL_SKIP_NAME(t);
	if(t - name > 64 - 1)
		return FALSE;
	memcpy(name_buffer, name, t - name);
	name_buffer[t - name] = 0;
	offset = 0;
	while(TRUE)
	{
		offset += members[pos].param.struct_offset;
		for(pos--; pos != 0 && members[pos].member_count == 1; pos--);
		for(i = pos + 1; i < pos + members[pos].member_count; i += members[i].member_count)
		{
			if(marshal_parser_compare_name(name_buffer, members[i].name))
			{
			//	printf("member found!!!\n");
				if(members[i].type >= MARSHAL_TYPE_END_OF_INTEGERS)
				{
					printf("Marshal Error: No identifyer must be of integer type.\n");
					return FALSE;
				}
			//	printf("offset = %i\n", (int)(members[i].param.struct_offset - offset));
				members[i].included = MARSHAL_PMI_IGNORE;
				*output_offset = (int)(members[i].param.struct_offset - offset);
				*output_type = members[i].type;
				return TRUE;
			}
		//	marshal_parser_print(members[i].name);
		//	printf("[%u] \n", i);
		}
		if(pos == 0)
		{
			printf("Marshal Error: No identifyer found for union.\n");
			return FALSE;
		}
		if(members[pos].indirection_expressions != NULL)
		{
			printf("Marshal Error: No identifyer found for union, in the same memory block.\n");
			return FALSE;
		}
		if(members[pos].vector.value != 1)
		{
			printf("Marshal Error: No identifyer found for union, identifyers cant be outside arrays.\n");
			return FALSE;
		}
	}
	return FALSE;
}



uint marshal_parser_layout_create_union_identifyer_outside(uint8 * buffer, MarshalParserMember *members, uint start, MarshalParserType *types, uint type_count)
{
	MarshalTypeID type;
	int offset;
	if(!marshal_parser_layout_find_offset(members, start, members[start].id, types, type_count, &offset, &type))
		return 0;
	return marshal_parser_layout_pack_compute(buffer, offset, type, FALSE, FALSE, FALSE, FALSE, NULL);
}





uint marshal_parser_layout_create(uint8 *layout_instructions, MarshalParserMember *member, uint member_count, uint member_select, MarshalParserType *types, uint type_count)
{
	uint8 *data, *header, *sub_header, *start, *member_start, compute_buffer[MARSHAL_PARSER_LAYOUT_COMPUTE_SIZE_MAX];
	size_t add = 0;
	MarshalSizeAlignment size_and_alignment, flexible_array_member;
	uint64 mult_add[2] = {42, 8};
	double dummy;
	char *s;
	uint8 *u8_header;
	int64 i64;
	uint16 u16;
	uint32 u32; 
	uint i, j, compute_buffer_size, identifyer = ~0;
	data = layout_instructions;
	start = data;
	data += sizeof(u16);
	u16 = member[member_select].type;
	memcpy(data, &u16, sizeof(u16));
	data += sizeof(u16);
	marshal_parser_layout_create_exclude(member, member_count, member[member_select].type);
/*	if(identifyer < member_count)
	{
		types[type_count].shared.member.identifyer_type = member[identifyer].type;
		types[type_count].shared.member.identifyer_offset = member[identifyer].offset;
	}else
	{
		types[type_count].shared.member.identifyer_type = ~0;
		types[type_count].shared.member.identifyer_offset = 0;
	}*/
	u8_header = data++;
	for(i = 0; i < 3  && ((member[member_select].alignment >> i) & 0x1); i++);
	*u8_header = i;

	if(u16 == 65)
		u16 += 0;


	if(MARSHAL_TYPE_IS_STRUCT(u16))
		if((add = marshal_parser_layout_create_struct_identifyer(data, &member[member_select], types, type_count)) != 0)
			*u8_header |= 4;
	data += add;

	/*	if(member[member_count - 1].vector.expression != NULL)
	{
		flexible_array_member = marshal_parser_layout_create_member_sizeof(&member[member_count - 1], types, type_count);
		mult_add[0] = flexible_array_member.size_of;
		mult_add[1] = size_and_alignment.size_of;
		i = marshal_expression_parser_dynamic_size(member[member_count - 1].vector.expression, data, member, member_count, types, type_count, mult_add);
	}else*/
	add = marshal_parser_layout_pack_compute_const(data, member[member_select].size_of);
	data += add;

	for(i = j = 0; i < member_count; i++)
		if(member[i].included == MARSHAL_PMI_SET)
			j++;
	if(j > 255)
	{
		return 0;
	}
	*data++ = j;
	if(j != 0)
	{
		if(member[member_select].param.struct_offset < (1 << 8) - 1)
		{
			*data++ = 0;
			for(i = member_select + 1; i < member_select + member[member_select].member_count; i += member[i].member_count)
			{
				if(member[i].included == MARSHAL_PMI_SET)
				{
					*data++ = (uint8)member[i].param.struct_offset;
					data[0] = marshal_parser_default(&member[i], types, &type_count, &data[1]) - 1;
					data += data[0] + 2;
				}
			}
		}else if(member[member_select].param.struct_offset < (1 << 16) - 1)
		{
			*data++ = 1;
			for(i = member_select + 1; i < member_select + member[member_select].member_count; i += member[i].member_count)
			{
				if(member[i].included == MARSHAL_PMI_SET)
				{
					u16 = (uint16)member[i].param.struct_offset;
					memcpy(data, &u16, sizeof(uint16));
					data += sizeof(uint16);
					data[0] = marshal_parser_default(&member[i], types, &type_count, &data[1]) - 1;
					data += data[0] + 2;
				}
			}
		}else 
		{
			*data++ = 0;
			for(i = member_select + 1; i < member_select + member[member_select].member_count; i += member[i].member_count)
			{
				if(member[i].included == MARSHAL_PMI_SET)
				{
					u32 = (uint32)member[i].param.struct_offset;
					memcpy(data, &u32, sizeof(uint32));
					data += sizeof(uint32);
					data[0] = marshal_parser_default(&member[i], types, &type_count, &data[1]) - 1;
					data += data[0] + 2;
				}
			}
		}
	}

//	printf("Struct layer header size %u %u\n", data - start, member[member_select].type);
	/* members */
	for(i = member_select + 1; i < member_select + member[member_select].member_count; i += member[i].member_count)
	{
		if(member[i].included == MARSHAL_PMI_INCLUDE)
		{
//			printf("\tmember %u [%u] ", i, (data - layout_instructions));
//			marshal_parser_print(member[i].name);
//			printf("\n");

			member_start = data;
			data += sizeof(uint16);

			compute_buffer_size = 0;
			compute_buffer[0] = 0;


			u16 = member[i].type;
			memcpy(data, &u16, sizeof(uint16));
			data += sizeof(uint16);

			u8_header = data;
			*u8_header = ((member[i].indirection_expressions != NULL) << MARSHAL_LAYOUT_MEMBER_HEADER_BIT_INDIRECTION);
			data++;




			if(MARSHAL_TYPE_IS_STRUCT(member[member_select].type))
			{
				if(member[i].param.struct_offset >= (1 << 8))
				{
					if(member[i].param.struct_offset < (1 << 16))
					{
						*u8_header |= 2 << MARSHAL_LAYOUT_MEMBER_HEADER_BIT_SIZE;
						u16 = (uint16)member[i].param.struct_offset;
						memcpy(data, &u16, sizeof(u16));
						data += sizeof(u16);			
					}else
					{
						*u8_header |= 3 << MARSHAL_LAYOUT_MEMBER_HEADER_BIT_SIZE;
						memcpy(data, &member[i].param.struct_offset, sizeof(member[i].param.struct_offset));
						data += sizeof(member[i].param.struct_offset);
					}
				}else if(member[i].param.struct_offset != 0)
				{
					*u8_header |= 1 << MARSHAL_LAYOUT_MEMBER_HEADER_BIT_SIZE;
					*data++ = (uint8)member[i].param.struct_offset;
				}
			}

			if(member[i].default_value != NULL) /* expressions */
			{
				if(member[i].type >= MARSHAL_TYPE_REAL16 && member[i].type <= MARSHAL_TYPE_REAL64)
					compute_buffer_size = marshal_expression_parser_dynamic_floating_point(member[i].default_value, data, types, type_count);
				else
					compute_buffer_size = marshal_expression_parser_dynamic_integer(member[i].default_value, data, types, type_count);
				if(compute_buffer_size != 0 &&
					(((data[0] & 7) == MARSHAL_PCT_INTEGER_COMPUTE) ||
						((data[0] & 7) == MARSHAL_PCT_DOUBLE_COMPUTE)))
				{
					data += compute_buffer_size;
					member[i].default_value = NULL;
					*u8_header |= ((compute_buffer_size != 0) << MARSHAL_LAYOUT_MEMBER_HEADER_BIT_EXPRESSION);
				}
			}

			if(member[i].indirection_expressions)
			{
				sub_header = data++;
				*sub_header = 0;
				s = member[i].indirection_expressions;
				if(s[0] == '[')
				{
					s++;
					while(0 != (compute_buffer_size = marshal_expression_parser_dynamic_size(s, data, member, i, types, type_count, NULL)))
					{
						if(++(*sub_header) == 8)
							break;
						data += compute_buffer_size;
						while(*s != ']' && *s != '\0')
							s++;
						if(*s++ != ']')
							break;
						MARSHAL_SKIP_WHITE_SPACE(s);
						if(*s != '[')
							break;
						s++;
					}
				}
				if(*sub_header)
					*u8_header |= 1 << MARSHAL_LAYOUT_MEMBER_HEADER_BIT_INDIRECTION_EXPRESSIONS;
				else
					data--;
			}
			if(member[i].vector.value > 1 || member[i].vector.expression != NULL)
			{
				if(MARSHAL_TYPE_IS_POINTER(member[i].type))
				{
					if(member[i].vector.expression != NULL)
					{
						mult_add[0] = 1;
						mult_add[1] = 0;
						data += marshal_expression_parser_dynamic_size(member[member_count - 1].vector.expression, data, member, i, types, type_count, mult_add);
					}else
						data += marshal_parser_layout_pack_compute_const(data, member[i].vector.value);
					member[i].vector.value = 1;
					*u8_header |= 1 << MARSHAL_LAYOUT_MEMBER_HEADER_BIT_VECTOR;
				}
			}
			if(MARSHAL_TYPE_IS_UNION(member[i].type))
			{
				MarshalTypeID type;
				int offset;
				if(marshal_parser_layout_find_offset(member, i, member[i].id, types, type_count, &offset, &type))
				{
					*u8_header |= 1 << MARSHAL_LAYOUT_MEMBER_HEADER_BIT_IDENTIFYER_OUTSIDE;
					data += marshal_parser_layout_pack_compute(data, offset, type, FALSE, FALSE, FALSE, FALSE, NULL);
				}
			}


			if(MARSHAL_TYPE_IS_UNION(member[member_select].type))
			{
				if(member[i].id == NULL || !marshal_expression_parser_const(member[i].id, types, type_count, &i64, &dummy, TRUE))
					i64 = i - member_select - 1;
				memcpy(data, &i64, sizeof(int64));
				data += sizeof(int64);
			}

			u16 = data - member_start;
			memcpy(member_start, &u16, sizeof(uint16));
		}
	}

	u16 = (data - start);
	memcpy(start, &u16, sizeof(u16));
/*
	marshal_parser_layout_print(layout_instructions, member);

	{
		MarshalParserLayoutStructHeader header;
		MarshalParserLayoutStructMember m;
		uint8 *loop;
		if(member[member_select].type == 64)
			member_select += 0;
		loop = marshal_parser_layout_header_unpack(layout_instructions, &header);
		for(i = member_select + 1; i < member_select + member[member_select].member_count; i += member[i].member_count)
		{
			if(member[i].included == MARSHAL_PMI_INCLUDE)
				loop = marshal_parser_layout_member_unpack(loop, &m, 0);
		}
	}*/
	return data - layout_instructions;
}