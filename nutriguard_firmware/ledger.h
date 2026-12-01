#pragma once
#include "assay.h"
#include "card.h"
bool ledgerBegin();
String recordId(const Strip &s);
bool hasPending(const Strip &s);
bool stageResult(const Strip &s, unsigned category, uint16_t flags, uint32_t timestamp,
                 const assay::Profile &profile, const assay::RGB white[], const assay::RGB uv[]);
bool finishCard(const Strip &s, uint16_t &flags, unsigned &category);
String syncOne();
