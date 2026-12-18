#ifndef MANAGERC_CLI_H
#define MANAGERC_CLI_H

#ifdef __cplusplus
extern "C" {
#endif

int mc_introspect_main(int argc, char **argv);
int mc_dump_main(int argc, char **argv);
int mc_diff_contracts_main(int argc, char **argv);
int mc_prof_dump_main(int argc, char **argv);

#ifdef __cplusplus
}
#endif

#endif /* MANAGERC_CLI_H */
