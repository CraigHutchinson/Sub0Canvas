# The library's modules: THE list of what belongs to which module and what each may use (docs/MODULES.md holds the design and why). Plain calls of
# sub0canvas_module(), so that the build (cmake/module_targets.cmake), the boundary check (tools/check_modules.cmake) and the area gate
# (tools/area_gate.cmake) read one account; each defines the function for itself.
#
#   sub0canvas_module(<name>
#     SOURCES <file>...   in lib/src (none: a header-only module)
#     HEADERS <file>...   in lib/include/sub0canvas (public), lib/internal (shared with the tools in app/, no part of the interface) or lib/src (private)
#     DEPENDS <name>...   the modules it may include and link directly ("protocol" is protocol/); what they depend on comes with them
#     TESTS   <name>...   lib/tests/<name>.cpp, linked against this module alone: a test that needs more belongs to a module higher up
#     TEST_DEPENDS <name>...  further modules those tests use, for the cases that check behaviour across modules (the module itself may not)
#     BENCH   <text>...   benchmark row filters (Sub0Canvas_Bench --filter): every row belongs to exactly one module
#     EXTERNAL <target>...) third-party targets its sources use
#
# A new file under lib/ must be listed here. A new DEPENDS is a design change: say why in the commit.

sub0canvas_module(support
  HEADERS hash.hpp json_util.hpp scan.hpp text_chunk.hpp reply_framing.hpp
  EXTERNAL simdjson::simdjson
  BENCH "roofline ")

sub0canvas_module(content
  SOURCES content_id.cpp
  HEADERS content_id.hpp)

sub0canvas_module(envelope
  SOURCES envelope.cpp
  HEADERS envelope.hpp
  DEPENDS support content
  EXTERNAL simdjson::simdjson
  TESTS test_envelope)

sub0canvas_module(blocks
  SOURCES blocks.cpp markers.cpp python_provider.cpp cmake_provider.cpp c_family_provider.cpp javascript_provider.cpp declared_provider.cpp shell_providers.cpp document_providers.cpp names.cpp
  HEADERS blocks.hpp names.hpp cmake_syntax.hpp content_signs.hpp markers.hpp outline_targets.hpp region_markers.hpp treesitter_engine.hpp
  DEPENDS support
  EXTERNAL sub0canvas_treesitter_c
  TESTS test_blocks test_treesitter
  BENCH "C++ outliner")

sub0canvas_module(source
  HEADERS source.hpp memory_source.hpp composed_source.hpp)

sub0canvas_module(layers
  SOURCES layer.cpp source_anchor.cpp
  HEADERS layer.hpp layer_json.hpp source_anchor.hpp anchor_json.hpp
  DEPENDS support)

sub0canvas_module(folding
  SOURCES outline.cpp fold_overlays.cpp fold_budget.cpp fold_project.cpp fold_focus.cpp
  HEADERS outline.hpp fold_budget.hpp fold_floor.hpp fold_focus.hpp fold_overlays.hpp fold_plan.hpp fold_labels.hpp
  DEPENDS blocks support source layers
  EXTERNAL simdjson::simdjson
  TESTS test_folding
  TEST_DEPENDS identity
  BENCH "foldRegions" "marker read" "fold view")

sub0canvas_module(view_definition
  SOURCES view_definition.cpp
  HEADERS view_definition.hpp
  DEPENDS folding support
  TESTS test_view_definition
  BENCH "saved view ")

sub0canvas_module(replies
  SOURCES skeleton.cpp edits.cpp canvas.cpp turn_control.cpp
  HEADERS skeleton.hpp edits.hpp canvas.hpp canvas_source.hpp reply_forms.hpp turn_control.hpp reply_rows.hpp edit_apply.hpp
  DEPENDS folding blocks support source content
  TESTS test_edits test_canvas_model test_replies test_turn_control test_views
  TEST_DEPENDS identity
  BENCH "applyReply" "stream guard")

sub0canvas_module(log
  SOURCES event.cpp frontier.cpp
  HEADERS event.hpp frontier.hpp event_json.hpp
  DEPENDS support)

sub0canvas_module(store
  SOURCES store.cpp inbox.cpp activity.cpp link_policy.cpp link_audit.cpp visibility.cpp
  HEADERS store.hpp inbox.hpp activity.hpp visibility.hpp link_policy.hpp store_json.hpp
  DEPENDS log layers support content
  TESTS test_store test_inbox
  TEST_DEPENDS document
  BENCH "store replay" "store emit" "store putLayer" "store snapshotJson" "inbox ")

sub0canvas_module(catalog
  SOURCES view_catalog.cpp
  HEADERS view_catalog.hpp
  DEPENDS store content support
  TESTS test_view_catalog)

sub0canvas_module(identity
  SOURCES block_index.cpp hunks.cpp body_store.cpp
  HEADERS block_index.hpp hunks.hpp body_store.hpp block_json.hpp
  DEPENDS blocks support content
  TESTS test_block_index test_corpus
  TEST_DEPENDS replies
  BENCH "index cold" "index incremental" "index warm" "revive scan")

sub0canvas_module(document
  SOURCES layer_text.cpp snapshot.cpp layer_cut.cpp
  HEADERS doc_layers.hpp layer_cut.hpp projection.hpp
  DEPENDS identity layers store replies support
  TESTS test_doc_layers test_attempt_replay test_hunks
  BENCH "layeredJson")

sub0canvas_module(git
  SOURCES git_plumbing.cpp
  HEADERS git_plumbing.hpp
  DEPENDS source support
  BENCH "git ")

sub0canvas_module(table_reader
  SOURCES read_native_block_table.cpp
  HEADERS block_row.hpp native_block_reader.hpp native_block_records.hpp
  DEPENDS protocol
  BENCH "native protocol")

sub0canvas_module(history
  SOURCES revision_index.cpp block_table.cpp native_block_table.cpp
  HEADERS revision_index.hpp block_table.hpp native_block_table.hpp
  DEPENDS identity git table_reader support
  TESTS test_revision_index test_block_table test_native_block_table
  TEST_DEPENDS replies document
  BENCH "history " "block table")

sub0canvas_module(query
  SOURCES query.cpp
  HEADERS query.hpp
  DEPENDS document store envelope support
  TESTS test_query
  BENCH "query ")

sub0canvas_module(review
  SOURCES anchor.cpp resolver.cpp claims.cpp view.cpp session.cpp presence.cpp canvas_events.cpp scope_removal.cpp virtual_blocks.cpp
  HEADERS virtual_blocks.hpp anchor.hpp resolver.hpp claims.hpp view.hpp session.hpp presence.hpp canvas_events.hpp scope_removal.hpp
  DEPENDS identity layers log store history git replies folding support
  TESTS test_claims test_resolver test_views_sessions test_scope_removal test_plan_edit test_virtual_blocks
  BENCH "claims " "resolver " "session ")

sub0canvas_module(commands
  SOURCES review_commands.cpp command_gate.cpp
  HEADERS review_commands.hpp command_gate.hpp
  DEPENDS envelope store layers identity review support
  TESTS test_review_commands test_command_gate)
