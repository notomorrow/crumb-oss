// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Depot/DepotSchema.hpp>

namespace CR {

namespace {

constexpr StringView kSchemaSteps[] = {
	"CREATE TABLE Server ("
	"Key INTEGER PRIMARY KEY CHECK (Key = 1), "
	"ServerId TEXT NOT NULL, "
	"NextChange INTEGER NOT NULL, "
	"CreatedTime INTEGER NOT NULL);"

	"CREATE TABLE Users ("
	"Id INTEGER PRIMARY KEY, "
	"Name TEXT NOT NULL, "
	"FoldedName TEXT NOT NULL UNIQUE, "
	"PasswordHash TEXT NOT NULL DEFAULT '', "
	"State INTEGER NOT NULL DEFAULT 0, "
	"CreatedTime INTEGER NOT NULL);"

	"CREATE TABLE Tokens ("
	"Hash BLOB PRIMARY KEY NOT NULL, "
	"User INTEGER NOT NULL REFERENCES Users (Id) ON DELETE CASCADE, "
	"CreatedTime INTEGER NOT NULL, "
	"ExpiryTime INTEGER NOT NULL) WITHOUT ROWID;"
	"CREATE INDEX TokensByUser ON Tokens (User);"

	"CREATE TABLE Depots ("
	"Id INTEGER PRIMARY KEY, "
	"Name TEXT NOT NULL, "
	"FoldedName TEXT NOT NULL UNIQUE, "
	"CreatedTime INTEGER NOT NULL);"

	"CREATE TABLE Streams ("
	"Id INTEGER PRIMARY KEY, "
	"Depot INTEGER NOT NULL REFERENCES Depots (Id), "
	"Name TEXT NOT NULL, "
	"FoldedName TEXT NOT NULL, "
	"Parent INTEGER REFERENCES Streams (Id), "
	"CreatedChange INTEGER NOT NULL DEFAULT 0, "
	"State INTEGER NOT NULL DEFAULT 0, "
	"CreatedTime INTEGER NOT NULL, "
	"UNIQUE (Depot, FoldedName));"

	"CREATE TABLE Files ("
	"Id INTEGER PRIMARY KEY, "
	"Stream INTEGER NOT NULL REFERENCES Streams (Id), "
	"Path TEXT NOT NULL, "
	"FoldedPath TEXT NOT NULL, "
	"HeadChange INTEGER NOT NULL, "
	"HeadAction INTEGER NOT NULL, "
	"UNIQUE (Stream, FoldedPath));"

	"CREATE TABLE Changes ("
	"Id INTEGER PRIMARY KEY, "
	"Stream INTEGER NOT NULL REFERENCES Streams (Id), "
	"User INTEGER NOT NULL REFERENCES Users (Id), "
	"Workspace INTEGER, "
	"WorkspaceName TEXT NOT NULL, "
	"Time INTEGER NOT NULL, "
	"Description TEXT NOT NULL, "
	"SubmitKey TEXT UNIQUE);"
	"CREATE INDEX ChangesByStream ON Changes (Stream, Id DESC);"

	"CREATE TABLE Revisions ("
	"File INTEGER NOT NULL REFERENCES Files (Id), "
	"Change INTEGER NOT NULL REFERENCES Changes (Id), "
	"Number INTEGER NOT NULL, "
	"Action INTEGER NOT NULL, "
	"TypeBase INTEGER NOT NULL, "
	"TypeFlags INTEGER NOT NULL, "
	"KeepHead INTEGER NOT NULL, "
	"Content BLOB, "
	"Size INTEGER NOT NULL, "
	"SourceFile INTEGER REFERENCES Files (Id), "
	"PRIMARY KEY (File, Change DESC)) WITHOUT ROWID;"
	"CREATE INDEX RevisionsByChange ON Revisions (Change, File);"

	"CREATE TABLE Integrations ("
	"TargetFile INTEGER NOT NULL REFERENCES Files (Id), "
	"TargetChange INTEGER NOT NULL, "
	"SourceFile INTEGER NOT NULL REFERENCES Files (Id), "
	"SourceFirstChange INTEGER NOT NULL, "
	"SourceLastChange INTEGER NOT NULL, "
	"How INTEGER NOT NULL, "
	"PRIMARY KEY (TargetFile, TargetChange)) WITHOUT ROWID;"
	"CREATE INDEX IntegrationsBySource ON Integrations (SourceFile, SourceLastChange);"

	"CREATE TABLE Contents ("
	"Id BLOB PRIMARY KEY NOT NULL, "
	"Size INTEGER NOT NULL, "
	"NumChunks INTEGER NOT NULL, "
	"Verified INTEGER NOT NULL) WITHOUT ROWID;"

	"CREATE TABLE ContentChunks ("
	"Content BLOB NOT NULL REFERENCES Contents (Id), "
	"Idx INTEGER NOT NULL, "
	"Chunk BLOB NOT NULL, "
	"Offset INTEGER NOT NULL, "
	"Size INTEGER NOT NULL, "
	"PRIMARY KEY (Content, Idx)) WITHOUT ROWID;"

	"CREATE TABLE Chunks ("
	"Hash BLOB PRIMARY KEY NOT NULL, "
	"Size INTEGER NOT NULL, "
	"StoredSize INTEGER NOT NULL, "
	"Codec INTEGER NOT NULL, "
	"Location INTEGER NOT NULL, "
	"StagedTime INTEGER) WITHOUT ROWID;"
	"CREATE INDEX ChunksByStagedTime ON Chunks (StagedTime) WHERE StagedTime IS NOT NULL;"

	"CREATE TABLE Workspaces ("
	"Id INTEGER PRIMARY KEY, "
	"Name TEXT NOT NULL, "
	"FoldedName TEXT NOT NULL UNIQUE, "
	"Owner INTEGER NOT NULL REFERENCES Users (Id), "
	"Host TEXT NOT NULL, "
	"Root TEXT NOT NULL, "
	"Stream INTEGER NOT NULL REFERENCES Streams (Id), "
	"View TEXT NOT NULL, "
	"CreatedTime INTEGER NOT NULL, "
	"UpdatedTime INTEGER NOT NULL);"
	"CREATE INDEX WorkspacesByOwner ON Workspaces (Owner);"

	"CREATE TABLE PendingChanges ("
	"Id INTEGER PRIMARY KEY AUTOINCREMENT, "
	"Workspace INTEGER NOT NULL REFERENCES Workspaces (Id) ON DELETE CASCADE, "
	"Description TEXT NOT NULL, "
	"CreatedTime INTEGER NOT NULL);"
	"CREATE INDEX PendingChangesByWorkspace ON PendingChanges (Workspace);"

	"CREATE TABLE Opened ("
	"Workspace INTEGER NOT NULL REFERENCES Workspaces (Id) ON DELETE CASCADE, "
	"FoldedPath TEXT NOT NULL, "
	"Path TEXT NOT NULL, "
	"PendingChange INTEGER NOT NULL DEFAULT 0, "
	"Action INTEGER NOT NULL, "
	"BaseChange INTEGER NOT NULL, "
	"TypeBase INTEGER NOT NULL, "
	"TypeFlags INTEGER NOT NULL, "
	"KeepHead INTEGER NOT NULL, "
	"MoveSource TEXT, "
	"PRIMARY KEY (Workspace, FoldedPath)) WITHOUT ROWID;"

	"CREATE TABLE Locks ("
	"File INTEGER PRIMARY KEY REFERENCES Files (Id), "
	"Workspace INTEGER NOT NULL REFERENCES Workspaces (Id) ON DELETE CASCADE);"
	"CREATE INDEX LocksByWorkspace ON Locks (Workspace);"

	"CREATE TABLE Shelves ("
	"PendingChange INTEGER PRIMARY KEY REFERENCES PendingChanges (Id) ON DELETE CASCADE, "
	"Owner INTEGER NOT NULL REFERENCES Users (Id), "
	"Time INTEGER NOT NULL);"

	"CREATE TABLE ShelvedFiles ("
	"PendingChange INTEGER NOT NULL REFERENCES Shelves (PendingChange) ON DELETE CASCADE, "
	"FoldedPath TEXT NOT NULL, "
	"Path TEXT NOT NULL, "
	"Action INTEGER NOT NULL, "
	"BaseChange INTEGER NOT NULL, "
	"TypeBase INTEGER NOT NULL, "
	"TypeFlags INTEGER NOT NULL, "
	"KeepHead INTEGER NOT NULL, "
	"Content BLOB, "
	"Size INTEGER NOT NULL, "
	"MoveSource TEXT, "
	"PRIMARY KEY (PendingChange, FoldedPath)) WITHOUT ROWID;"

	"CREATE TABLE SubmitPlans ("
	"Key TEXT PRIMARY KEY NOT NULL, "
	"Workspace INTEGER NOT NULL REFERENCES Workspaces (Id) ON DELETE CASCADE, "
	"PendingChange INTEGER NOT NULL, "
	"User INTEGER NOT NULL REFERENCES Users (Id), "
	"Description TEXT NOT NULL, "
	"CreatedTime INTEGER NOT NULL, "
	"UNIQUE (Workspace, PendingChange)) WITHOUT ROWID;"
	"CREATE INDEX SubmitPlansByTime ON SubmitPlans (CreatedTime);"

	"CREATE TABLE SubmitPlanFiles ("
	"Plan TEXT NOT NULL REFERENCES SubmitPlans (Key) ON DELETE CASCADE, "
	"Idx INTEGER NOT NULL, "
	"Path TEXT NOT NULL, "
	"Action INTEGER NOT NULL, "
	"BaseChange INTEGER NOT NULL, "
	"TypeBase INTEGER NOT NULL, "
	"TypeFlags INTEGER NOT NULL, "
	"KeepHead INTEGER NOT NULL, "
	"Content BLOB, "
	"Size INTEGER NOT NULL, "
	"MoveSource TEXT NOT NULL, "
	"PRIMARY KEY (Plan, Idx)) WITHOUT ROWID;"

	"CREATE TABLE TypeMap ("
	"Position INTEGER PRIMARY KEY, "
	"Pattern TEXT NOT NULL, "
	"Type TEXT NOT NULL);"

	"CREATE TABLE Permissions ("
	"Position INTEGER PRIMARY KEY, "
	"Subject TEXT NOT NULL, "
	"IsGroup INTEGER NOT NULL, "
	"Level INTEGER NOT NULL, "
	"Pattern TEXT NOT NULL);",

	"ALTER TABLE Opened ADD COLUMN NeedsResolve INTEGER NOT NULL DEFAULT 0;"
	"ALTER TABLE Opened ADD COLUMN ResolvedHow INTEGER NOT NULL DEFAULT 0;"
	"ALTER TABLE Opened ADD COLUMN MoveTarget TEXT;"
	"ALTER TABLE Opened ADD COLUMN LockFile INTEGER REFERENCES Files (Id);"
	"UPDATE Opened SET LockFile = (SELECT f.Id FROM Files f JOIN Workspaces w ON w.Stream = f.Stream "
	"WHERE w.Id = Opened.Workspace AND f.FoldedPath = Opened.FoldedPath) WHERE Action != 0;"
	"ALTER TABLE Locks ADD COLUMN Time INTEGER NOT NULL DEFAULT 0;"
	"ALTER TABLE PendingChanges ADD COLUMN CreateKey TEXT;"
	"CREATE UNIQUE INDEX PendingChangesByCreateKey ON PendingChanges (CreateKey) WHERE CreateKey IS NOT NULL;",
};

} // namespace

Span<const StringView> GetDepotSchemaSteps()
{
	return kSchemaSteps;
}

} // namespace CR
