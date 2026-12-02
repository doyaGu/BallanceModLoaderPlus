#include "BML/Command.hpp"

int BML_TestCommandCppFacade(const BML::Mod::Context &ctx) {
    BML::Command::Definition definition;
    definition.Name = "cpp-command";

    auto result = ctx.Commands().Register(
        definition,
        [](const BML::Command::Call &call) {
            return call.TryReply("executed") ? BML_COMMAND_STATUS_SUCCESS
                                             : BML_COMMAND_STATUS_FAILURE;
        },
        [](const BML::Command::CompleteContext &complete) {
            return complete.AddCandidate("candidate");
        });
    if (!result)
        return result.Code();

    auto handle = std::move(result).Value();
    const auto commands = ctx.Commands().List();
    const auto found = ctx.Commands().Find("cpp-command");
    const auto executed = ctx.Commands().Execute("cpp-command");
    const int closeStatus = handle.Cancel().Code();
    return commands && !commands.Value().empty() && found && executed &&
                   executed.Value() == BML_COMMAND_STATUS_SUCCESS
               ? closeStatus
               : BML_ERROR_FAIL;
}
