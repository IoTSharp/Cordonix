#ifndef CDX_RUN_FILE_H
#define CDX_RUN_FILE_H

/* --run consumes the same arguments object as MCP. Keep stdout machine-readable. */
static int run_program_file(FILE *file, cdx_cancel_handle cancel) {
    char *input = NULL;
    char summary[CDX_CALL_SUMMARY_BYTES];
    cdx_json request = {0};
    cdx_execution_outcome outcome;
    cdx_json_output output;
    size_t length;
    int result = 2;
    cdx_json_output_init(&output);
    if (!file) {
        (void)fputs("Cannot open --run arguments file.\n", stderr);
        cdx_json_raw(&output, "{\"status\":\"io_error\",\"started\":false,\"message\":\"Cannot open --run arguments file\"}");
        goto done;
    }
    input = (char *)malloc(INPUT_LIMIT + 1u);
    if (!input) { if (file != stdin) fclose(file); return 1; }
    length = fread(input, 1, INPUT_LIMIT + 1u, file);
    if (ferror(file)) {
        if (file != stdin) fclose(file);
        (void)fputs("Cannot read --run arguments.\n", stderr);
        cdx_json_raw(&output, "{\"status\":\"io_error\",\"started\":false,\"message\":\"Cannot read --run arguments\"}");
        goto done;
    }
    if (file != stdin) fclose(file);
    if (length > INPUT_LIMIT || !cdx_json_parse(&request, input, length) ||
        request.nodes[0].type != CDX_JSON_OBJECT || cdx_json_get(&request, 0, "operation") >= 0) {
        (void)fputs("Expected one UTF-8 execute_program arguments object up to 1 MiB. Use --request for an operation envelope.\n", stderr);
        cdx_json_raw(&output, "{\"status\":\"validation_error\",\"started\":false,\"message\":\"Expected an execute_program arguments object\"}");
        goto done;
    }
    cdx_summarize_call("execute_program", &request, 0, summary);
    outcome = cdx_execute_program_call(&request, 0, cancel, &output);
    result = 1;
    if (!strcmp(outcome.status, "completed") && !output.failed) result = 0;
    else if (!strcmp(outcome.status, "validation_error")) result = 2;
    (void)fprintf(stderr, "%s · %s", summary, outcome.process_status ? outcome.process_status : "参数被拒绝，未启动");
    if (outcome.exit_code_known) (void)fprintf(stderr, " · 退出码 %llu", outcome.exit_code);
    if (!strcmp(outcome.status, "assertion_failed")) (void)fputs(" · Git 输出断言未通过", stderr);
    if (outcome.stdout_invalid || outcome.stderr_invalid)
        (void)fprintf(stderr, " · %s 解码失败，请查原始输出，勿重跑",
                      outcome.stdout_invalid ? (outcome.stderr_invalid ? "stdout/stderr" : "stdout") : "stderr");
    (void)fputc('\n', stderr);
done:
    send_output(&output);
    free(input);
    cdx_json_output_free(&output);
    cdx_json_free(&request);
    return result;
}

#endif
