#include "driver2.h"
#ifdef REDRIVER2_ENHANCED
#include "driver1/runtime/driving_games.h"
#endif
#include "scores.h"
#include "glaunch.h"
#include "mission.h"
#include "loadsave.h"

SCORE_TABLES ScoreTables;
PLAYER_SCORE gPlayerScore;

// [D] [T]
void InitialiseScoreTables(void)
{
	int i, j;

	for (i = 0; i < 4; i++)
	{
		for (j = 0; j < 2; j++)
			ResetTable(ScoreTables.GetawayTable[i][j]);

		for (j = 0; j < 2; j++)
			ResetTable(ScoreTables.CheckpointTable[i][j]);

		for (j = 0; j < 2; j++)
			ResetTable(ScoreTables.TrailblazerTable[i][j]);

		for (j = 0; j < 2; j++)
			ResetTable(ScoreTables.GateRaceTable[i][j]);

		ResetTable(ScoreTables.SurvivalTable[i][0]);
	}

	gPlayerScore.time = 0;
	gPlayerScore.P2time = 0;
	gPlayerScore.items = 0;
	gPlayerScore.P2items = 0;

	strcpy(gPlayerScore.name, "Mr.X");
}


// [D] [T]
void AddScoreToTable(SCORE_ENTRY *table, int entry)
{
	int i;

	i = 3;
	table = table + 4;
	while (entry <= i)
	{
		*table = table[-1];
		table--;
		i--;
	}

	table->time = gPlayerScore.time;
	table->items = gPlayerScore.items;

	strcpy(table->name, gPlayerScore.name);

#ifdef REDRIVER2_ENHANCED
	if (Driver1::drivingGame(gCurrentMissionNumber)) { Driver1SaveScoreTable(); return; }
#endif
	SaveCurrentProfile(1);
}

// [D] [T]
int CheckGetawayPlacing(SCORE_ENTRY *table)
{
	int i;

	i = 0;
	while (gPlayerScore.time == -1 || table->time != -1 && table->time <= gPlayerScore.time) 
	{
		i++;
		table++;

		if (i > 4)
			return -1;
	}

	return i;
}

// [D] [T]
int CheckTrailblazerPlacing(SCORE_ENTRY *table)
{
	int i;

	i = 0;

	do {
		if (gPlayerScore.items == -1) 
		{
			if (gPlayerScore.time != -1) 
			{
				if (table->time == -1) 
					return i;

				if (table->time < gPlayerScore.time)
					return i;

			}
		}
		else if (table->items == -1 || table->items < gPlayerScore.items)
		{
			return i;
		}

		i++;
		table++;

		if (i > 4)
			return -1;

	} while (true);
}

// [D] [T]
int CheckCheckpointPlacing(SCORE_ENTRY *table)
{
	int i;

	i = 0;
	while (gPlayerScore.time == -1 || table->time != -1 && table->time <= gPlayerScore.time) 
	{
		i++;
		table++;

		if (i > 4)
			return -1;
	}
	return i;
}

// [D] [T]
int CheckSurvivalPlacing(SCORE_ENTRY *table)
{
	int i;

	i = 0;
	while (gPlayerScore.time == -1 || table->time != -1 && gPlayerScore.time <= table->time) 
	{
		i++;
		table++;
		if (i > 4) 
			return -1;
	}
	return i;
}

SCORE_ENTRY* CurrentScoreTable()
{
#ifdef REDRIVER2_ENHANCED
    if (IsDriver1City(GameLevel))
        return Driver1::drivingGame(gCurrentMissionNumber) ? Driver1ScoreTable() : nullptr;
#endif
    switch (GameType)
    {
    case GAME_GETAWAY: return ScoreTables.GetawayTable[GameLevel][gSubGameNumber];
    case GAME_GATERACE: return ScoreTables.GateRaceTable[GameLevel][gSubGameNumber];
    case GAME_CHECKPOINT: return ScoreTables.CheckpointTable[GameLevel][gSubGameNumber];
    case GAME_TRAILBLAZER: return ScoreTables.TrailblazerTable[GameLevel][gSubGameNumber];
    case GAME_SURVIVAL: return ScoreTables.SurvivalTable[GameLevel][gSubGameNumber];
    default: return NULL;
    }
}

int OnScoreTable(SCORE_ENTRY **tablept)
{
    SCORE_ENTRY* table = CurrentScoreTable();
    if (!table) return -1;
    if (tablept) *tablept = table;
    switch (GameType)
    {
    case GAME_GETAWAY: return CheckGetawayPlacing(table);
    case GAME_CHECKPOINT: return CheckCheckpointPlacing(table);
    case GAME_GATERACE:
    case GAME_TRAILBLAZER: return CheckTrailblazerPlacing(table);
    case GAME_SURVIVAL: return CheckSurvivalPlacing(table);
#ifdef REDRIVER2_ENHANCED
    case GAME_SECRET: return CheckGetawayPlacing(table);
#endif
    default: return -1;
    }
}

// [D] [T]
void ResetTable(SCORE_ENTRY *table)
{
	int i;

	i = 0;
	while (i < 5)
	{
		table->time = -1;
		table->items = -1;
		strcpy(table->name, "-");
		table++;
		i++;
	}
}





