
#include <string.h>
#include "forge.h"
#define MARSHAL_INTERNAL
#include "marshal.h"

char *marshal_expression_parser_text_to_number(char *text, int64 *integer_value, double *real_value, MarshalParserType *types, uint type_count, boolean *integer_output)
{
	uint i, j; 
	if((text[0] >= 'A' && text[0] <= 'Z') || (text[0] >= 'a' && text[0] <= 'z'))
	{
		for(i = 0; i < type_count; i++)
		{
			if(types[i].block_type == MARSHAL_PARSE_DEFINE)
			{
				for(j = 0; text[j] == types[i].name[j] && ((text[j] >= 'A' && text[j] <= 'Z') || (text[j] >= 'a' && text[j] <= 'z') || (text[j] >= '0' && text[j] <= '9') || text[j] == '_'); j++);
				if((text[j] < 'A' || text[j] > 'Z') && (text[j] < 'a' || text[j] > 'z') && (text[j] < '0' || text[j] > '9') && text[j] != '_' &&
				   (types[i].name[j] < 'A' || types[i].name[j] > 'Z') && (types[i].name[j] < 'a' || types[i].name[j] > 'z') && (types[i].name[j] < '0' || types[i].name[j] > '9') && types[i].name[j] != '_')
				{
					*integer_value = types[i].shared.value.integer;
					*real_value = (double)types[i].shared.value.real;
					return text + j;
				}
			}
		}
		return NULL;
	}else if((text[0] < '0' || text[0] > '9') && text[0] != '.' && text[0] != '-')
	{
//		char character[2] = {0, 0};
//		character[0] = text[0];
//		printf("Marshal Error: Character is not a valid value \"%s\"\n", character);
		return NULL;
	}else
	{
		boolean decimal;
		text += f_text_parce_real(text, integer_value, real_value, &decimal);
		if(decimal)
			*integer_output = FALSE;
		return text;
	}
}


typedef enum{
	MARSHAL_EPCO_NOT_WRITTEN,
	MARSHAL_EPCO_NOT_WRITTEN_WITH_MODULO,
	MARSHAL_EPCO_INTEGER,
	MARSHAL_EPCO_INTEGER_WITH_MODULO,
	MARSHAL_EPCO_DOUBLE,
	MARSHAL_EPCO_DOUBLE_WITH_MODULO
}MarshalExpressionParserConstOutput;


char *marshal_expression_parser_const_internal(char *expression, MarshalExpressionParserConstOutput *output, MarshalParserType *types, uint type_count, int64 *output_value_integer, double *output_value_double, uint presidence)
{
	int64 input_value_integer = 42;
	double input_value_double = 42;
	char *next, operator;
	uint operator_presidence;
	MarshalExpressionParserConstOutput output_next;
	boolean integer = TRUE;
	if(NULL == (next = marshal_expression_parser_text_to_number(expression, output_value_integer, output_value_double, types, type_count, &integer)))
		next = expression;
	else if(*output == MARSHAL_EPCO_NOT_WRITTEN)
		*output = MARSHAL_EPCO_INTEGER;
	if(!integer && *output < MARSHAL_EPCO_DOUBLE)
		*output += MARSHAL_EPCO_DOUBLE - MARSHAL_EPCO_INTEGER;
	while(*next <= ' ' && *next != '\0')
		next++;
	operator = *next;
	switch(operator)
	{
		case '+' :
		case '-' :
			operator_presidence = 3;
		break;
		case '*' :
		case '/' :
		case '%' :
			operator_presidence = 4;
		break;
		case '<' :
			operator_presidence = 4;
		break; 
		case '(' :
			operator_presidence = 2;
		break;
		case ')' :
			operator_presidence = 1;
		break;
		default :
			return "";
	}	
	if(presidence >= operator_presidence && operator != '(')
	{
		return next;
	}
	next++;
	while(*next <= ' ' && *next != '\0')
		next++;

	next = marshal_expression_parser_const_internal(next, &output_next, types, type_count, &input_value_integer, &input_value_double, operator_presidence);
	if(output_next == MARSHAL_EPCO_NOT_WRITTEN)
		return NULL;
	if(output_next > *output)
		*output = output_next;
	*output |= output_next & 1;

	switch(operator)
	{	
		case '+' :
//	printf("Add %i %i\n", (int)*output_value_integer, (int)input_value_integer);
			*output_value_integer += input_value_integer;
			*output_value_double += input_value_double;
		break;
		case '-' :
//	printf("Sub %i %i\n", (int)*output_value_integer, (int)input_value_integer);
			*output_value_integer -= input_value_integer;
			*output_value_double -= input_value_double;
		break;
		case '*' :
//	printf("Mult %i %i\n", (int)*output_value_integer, (int)input_value_integer);
			*output_value_integer *= input_value_integer;
			*output_value_double *= input_value_double;
		break;
		case '/' :
//	printf("Div %i %i\n", (int)*output_value_integer, (int)input_value_integer);
			*output_value_integer /= input_value_integer;
			*output_value_double /= input_value_double;
		break;
		case '%' :
//			printf("Mod %i %i\n", (int)*output_value_integer, (int)input_value_integer);
			*output_value_integer %= input_value_integer;
			*output_value_double = 0;
			*output |= 1;
		break;
		case '(' :
			*output_value_integer = input_value_integer;
			*output_value_double = input_value_double;	
			if(*next != ')')
			{
				printf("Error: missing closing brace\n");
				return NULL;
			}
			next++; // skip other brace;
			while(*next <= ' ' && *next != '\0')
				next++;
		return next;
	}
	next = marshal_expression_parser_const_internal(next, output, types, type_count, output_value_integer, output_value_double, presidence);
	return next;
}



boolean marshal_expression_parser_const(char *expression, MarshalParserType *types, uint type_count, int64 *output_value_integer, double *output_value_double, boolean integer_only)
{
	MarshalExpressionParserConstOutput output = MARSHAL_EPCO_NOT_WRITTEN;
	*output_value_integer = 1.0;
	*output_value_double = 1.0;
	while(expression != 0 && *expression != '\0')
		expression = marshal_expression_parser_const_internal(expression, &output, types, type_count, output_value_integer, output_value_double, 0);
	return output != MARSHAL_EPCO_NOT_WRITTEN && (!integer_only || output < MARSHAL_EPCO_DOUBLE) && output < MARSHAL_EPCO_DOUBLE_WITH_MODULO;
}

typedef struct{
	int64 mult_value;
	int64 mult_divisor; 
	int64 add_value;
	int64 add_divisor; 
}MarshalIntegerExpressionValue;

char *marshal_expression_parser_dynamic_internal(char *expression, MarshalParserMember *members, uint current_member, MarshalParserType *types, uint type_count, MarshalIntegerExpressionValue *output_value_integer, double *output_value_doubles, uint presidence, int32 *variable_offset, uint32 *variable_type, boolean *integer)
{
	MarshalIntegerExpressionValue input_value_integer = {0, 1, 0, 1};
	int64 int_value, tmp_a, tmp_b;
	double input_value_doubles[2] = {0.0, 0.0}, double_value;
	char *next, operator;
	uint i, j, operator_presidence;
	if(NULL != (next = marshal_expression_parser_text_to_number(expression, &int_value, &double_value, types, type_count, integer)))
	{
		output_value_integer->mult_value = 0;
		output_value_integer->mult_divisor = 1;
		output_value_integer->add_value = int_value;
		output_value_integer->add_divisor = 1;
		output_value_doubles[0] = 0.0;
		output_value_doubles[1] = double_value;
	}
	else if((*expression == 'X' || *expression == 'x') && 
			(expression[1] < 'A' || expression[1] > 'Z') && 
			(expression[1] < 'a' || expression[1] > 'z') && 
			(expression[1] < '0' || expression[1] > '9') && 
			(expression[1] != '_'))
	{
		*variable_type = 0xFFFFFFFE;
		output_value_integer->mult_value = 1;
		output_value_integer->mult_divisor = 1;
		output_value_integer->add_value = 0;
		output_value_integer->add_divisor = 1;
		output_value_doubles[0] = 1.0;
		output_value_doubles[1] = 0.0;
		next = &expression[1];
	}else
	{
		next = expression;
		MARSHAL_SKIP_NAME(next);
		if(expression != next)
		{
			if(!marshal_parser_layout_find_offset(members, current_member, expression, types, type_count, variable_offset, variable_type))
			{
				printf("Marshal Error: Variable in dynamic expression Undefined\n");
				return NULL;
			}
		}
	}
	while(*next <= ' ' && *next != '\0')
		next++;
	operator = *next;
	switch(operator)
	{
		case '+' :
		case '-' :
			operator_presidence = 3;
		break;
		case '*' :
		case '/' :
		case '%' :
			operator_presidence = 4;
		break;
		case '<' :
			operator_presidence = 4;
		break;
		case '(' :
			operator_presidence = 2;
		break;
		case ')' :
			operator_presidence = 1;
		break;
		default :
			return "";
	}	
	if(presidence >= operator_presidence && operator != '(')
		return next;
	next++;
	while(*next <= ' ' && *next != '\0')
		next++;

	if(NULL == (next = marshal_expression_parser_dynamic_internal(next, members, current_member, types, type_count, &input_value_integer, input_value_doubles, operator_presidence, variable_offset, variable_type, integer)))
		return NULL;
	
	switch(operator)
	{	
		case '+' :
			output_value_integer->add_value = output_value_integer->add_value * input_value_integer.add_divisor + input_value_integer.add_value * output_value_integer->add_divisor;
			output_value_integer->add_divisor *= input_value_integer.add_divisor;
			output_value_doubles[0] += input_value_doubles[0];
			output_value_doubles[1] += input_value_doubles[1];
		break;
		case '-' :
			output_value_integer->add_value = output_value_integer->add_value * input_value_integer.add_divisor - input_value_integer.add_value * output_value_integer->add_divisor;
			output_value_integer->add_divisor *= input_value_integer.add_divisor;
			output_value_doubles[0] -= input_value_doubles[0];
			output_value_doubles[1] -= input_value_doubles[1];
		break;
		case '*' :
			output_value_integer->add_value *= input_value_integer.add_value;
			output_value_integer->add_divisor *= input_value_integer.add_divisor;
			output_value_integer->mult_value = output_value_integer->mult_value * input_value_integer.mult_divisor - input_value_integer.mult_value * output_value_integer->mult_divisor;
			output_value_integer->mult_divisor *= input_value_integer.mult_divisor;
			output_value_integer->mult_value *= input_value_integer.add_value;
			output_value_integer->mult_divisor *= input_value_integer.add_divisor;
			output_value_doubles[0] *= input_value_doubles[1];
			output_value_doubles[1] *= input_value_doubles[1];
		break;
		case '/' :
			output_value_integer->add_value *= input_value_integer.add_divisor;
			output_value_integer->add_divisor *= input_value_integer.add_value;
			output_value_integer->mult_divisor *= input_value_integer.add_value;
			output_value_integer->mult_value *= input_value_integer.add_divisor;
			output_value_doubles[0] /= input_value_doubles[1];
			output_value_doubles[1] /= input_value_doubles[1];
		break;
		case '(' :
			*output_value_integer = input_value_integer;
			output_value_doubles[0] = input_value_doubles[0];
			output_value_doubles[1] = input_value_doubles[1];
			if(*next != ')')
			{
				printf("Marshal Error: missing closing brace\n");
				return NULL;
			}
			next++; // skip other brace;
			while(*next <= ' ' && *next != '\0')
				next++;
		break;
	}
	next = marshal_expression_parser_dynamic_internal(next, members, current_member, types, type_count, output_value_integer, output_value_doubles, presidence, variable_offset, variable_type, integer);
	return next;
}


#define MARSHAL_PARSER_LAYOUT_SIZE_COMPUTE 6
#define MARSHAL_PARSER_LAYOUT_SIZE_TYPE MARSHAL_PARSER_LAYOUT_SIZE_COMPUTE + 1

boolean marshal_expression_parser_divide_integer(uint8 *buffer, MarshalParserMember *members, MarshalIntegerExpressionValue *int_values, uint32 offset, uint32 type)
{
	uint64 mult_add_values[2], divisor;
	uint i;
	int_values->add_value *= int_values->mult_divisor;
	int_values->mult_value *= int_values->add_divisor;
	divisor = int_values->mult_divisor * int_values->add_divisor;
	if(int_values->add_value < 0)
		mult_add_values[1] = -int_values->add_value;
	else	
		mult_add_values[1] = int_values->add_value;
	if(int_values->mult_value == 0)
	{
		mult_add_values[0] = 1;
	}else if(divisor > int_values->mult_value)
	{
		mult_add_values[1] /= int_values->mult_value;
		mult_add_values[0] = divisor / int_values->mult_value;
	}else
	{
		mult_add_values[1] /= divisor;
		mult_add_values[0] = int_values->mult_value / divisor;
	}
	return marshal_parser_layout_pack_compute(buffer, offset, type, int_values->add_value >= 0, divisor <= int_values->mult_value || int_values->mult_value == 0, FALSE, type == 0xFFFFFFFE, mult_add_values);
}

uint marshal_expression_parser_dynamic_size(char *expression, uint8 buffer[MARSHAL_PARSER_LAYOUT_SIZE_COMPUTE], MarshalParserMember *members, uint current_member, MarshalParserType *types, uint type_count, uint64 *mult_add)
{
	MarshalIntegerExpressionValue int_values = {0, 1, 0, 1};
	double double_values[2] = {0, 0};
	int variable_offset;
	uint32 variable_type = 0xFFFFFFFF;
	boolean integer = TRUE;
	if(NULL == marshal_expression_parser_dynamic_internal(expression, members, current_member, types, type_count, &int_values, double_values, 0, &variable_offset, &variable_type, &integer))
		return 0;
	if(variable_type == 0xFFFFFFFE || !integer)
		return 0;
	if(mult_add != NULL)
	{
		int_values.mult_value *= mult_add[0];
		int_values.add_value += mult_add[1] * int_values.add_divisor;
	}
	return marshal_expression_parser_divide_integer(buffer, members, &int_values, variable_offset, variable_type);
}

uint marshal_expression_parser_dynamic_integer(char *expression, uint8 buffer[MARSHAL_PARSER_LAYOUT_SIZE_COMPUTE], MarshalParserType *types, uint type_count)
{
	MarshalIntegerExpressionValue int_values = {0, 1, 0, 1};
	double double_values[2] = {0, 0};
	int variable_offset;
	uint32 variable_type = 0xFFFFFFFF;
	boolean integer = TRUE;
	if(NULL == marshal_expression_parser_dynamic_internal(expression, NULL, 0, types, type_count, &int_values, double_values, 0, &variable_offset, &variable_type, &integer))
		return 0;
	if(variable_type != 0xFFFFFFFE)
		return 0;
	if(integer)
		return marshal_expression_parser_divide_integer(buffer, NULL, &int_values, variable_offset, variable_type);
	return marshal_parser_layout_pack_compute(buffer, 0, 0xFFFFFFFF, TRUE, TRUE, TRUE, variable_type != 0xFFFFFFFE, double_values);
}

uint marshal_expression_parser_dynamic_floating_point(char *expression, uint8 buffer[MARSHAL_PARSER_LAYOUT_SIZE_COMPUTE], MarshalParserType *types, uint type_count)
{
	MarshalIntegerExpressionValue int_values = {0, 1, 0, 1};
	double double_values[2] = {0, 0};
	int variable_offset;
	uint32 variable_type = 0xFFFFFFFF;
	boolean integer = TRUE;
	if(NULL == marshal_expression_parser_dynamic_internal(expression, NULL, 0, types, type_count, &int_values, double_values, 0, &variable_offset, &variable_type, &integer))
		return 0;
	if(variable_type != 0xFFFFFFFE)
		return 0;
	return marshal_parser_layout_pack_compute(buffer, 0, 0xFFFFFFFF, TRUE, TRUE, TRUE, variable_type != 0xFFFFFFFE, double_values);
}
