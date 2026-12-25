/*
 * StepArp.h
 *
 * Arp and condition of a step, in one byte
 */
#ifndef STEPARP_H_
#define STEPARP_H_

#include <stdint.h>

//OpenElixir-02 step arp: the flam substeps of a step play the notes of a chord.
//one byte per step: chord (bits 0-3, ARP_REPEAT = every substep plays the step's note
//like a stock flam), direction (bit 4)
#define ARP_CHORD_MASK	0x0F
#define ARP_DIR_DOWN	0x10
enum ArpChordEnum
{
	ARP_REPEAT,
	ARP_MAJ,
	ARP_MIN,
	ARP_DIM,
	ARP_AUG,
	ARP_MAJ7,
	ARP_MIN7,
	ARP_DIM7,
	ARP_AUG7,
	ARP_NUM_CHORDS
};
//Condition of a step: in which passes of its track it plays, a:b = in pass a of every b.
//0 always, 1:2 2:2 1:3 2:3 3:3 1:4 2:4 3:4 4:4. It shares the byte with the arp: without a condition the byte
//is the arp (< 32), else 32 + (condition-1) * 18 + chord + 9 (down)
#define STEP_NUM_CONDITIONS	10
#define STEP_NUM_PASSES		12		//all conditions repeat after this many
static inline uint8_t seq_packStep(const uint8_t arp, const uint8_t condition)
{
	uint8_t chord = arp & ARP_CHORD_MASK;
	if(chord >= ARP_NUM_CHORDS)
		chord = ARP_REPEAT;
	if(condition == 0 || condition >= STEP_NUM_CONDITIONS)
		return chord | (arp & ARP_DIR_DOWN);
	return (uint8_t)(32 + (condition-1) * 2*ARP_NUM_CHORDS + chord + (arp & ARP_DIR_DOWN ? ARP_NUM_CHORDS : 0));
}
static inline uint8_t seq_arpOf(const uint8_t packed)
{
	if(packed < 32)
		return packed;
	const uint8_t arp = (packed - 32) % (2*ARP_NUM_CHORDS);
	return arp >= ARP_NUM_CHORDS ? (uint8_t)((arp - ARP_NUM_CHORDS) | ARP_DIR_DOWN) : arp;
}
static inline uint8_t seq_conditionOf(const uint8_t packed)
{
	const uint8_t condition = packed < 32 ? 0 : (uint8_t)(1 + (packed - 32) / (2*ARP_NUM_CHORDS));
	return condition < STEP_NUM_CONDITIONS ? condition : 0;
}

#endif /* STEPARP_H_ */
