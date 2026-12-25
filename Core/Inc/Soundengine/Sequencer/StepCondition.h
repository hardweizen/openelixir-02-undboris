/*
 * StepCondition.h
 *
 * Condition of a step: in which passes of its track it plays, a:b = in pass a of every b.
 * 0 always, 1:2 2:2 1:3 2:3 3:3 1:4 2:4 3:4 4:4
 */
#ifndef STEPCONDITION_H_
#define STEPCONDITION_H_

#include <stdint.h>

#define STEP_NUM_CONDITIONS	10
#define STEP_NUM_PASSES		12		//all conditions repeat after this many
static inline uint8_t seq_validCondition(const uint8_t condition)
{
	return condition < STEP_NUM_CONDITIONS ? condition : 0;
}

#endif /* STEPCONDITION_H_ */
