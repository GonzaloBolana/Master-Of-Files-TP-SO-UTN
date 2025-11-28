#include "query.h"

t_log *logger_query;
t_config* config_query;

// Ya no necesitamos la función de leer instrucciones
// t_list* leer_instrucciones_query(char* path_query); 

int main(int argc, char* argv[])
{
     if (argc < 4) {
        printf("Uso: %s [archivo_config] [nombre_archivo_query] [prioridad]\n", argv[0]);
        return EXIT_FAILURE;
     }
    
     char* archivo_config = argv[1]; 
     char* nombre_archivo = argv[2];
     int prioridad = atoi(argv[3]);

    // 1. INICIAR LOGGER Y CONFIG
    logger_query = iniciar_logger("Query.log", "QUERY-LOG", 1, LOG_LEVEL_INFO);
    config_query = iniciar_config(archivo_config);

    char* ip_master = config_get_string_value(config_query, "IP_MASTER");
    char* puerto_master = config_get_string_value(config_query, "PUERTO_MASTER");
    char* log_level = config_get_string_value(config_query, "LOG_LEVEL");

    log_info(logger_query, "Archivo config leido correctamente. IP=%s, PUERTO=%s, LOG_LEVEL=%s", 
        ip_master, puerto_master, log_level);

    int conexion_master = crear_conexion(ip_master, puerto_master, logger_query);
    if (conexion_master != -1) {
        log_info(logger_query, "## Conexión al Master exitosa. IP: %s, Puerto: %s", ip_master, puerto_master);
    } else {
        log_error(logger_query, "No se pudo conectar al Master");
        return EXIT_FAILURE;
    }
    
    // Handshake (Tipo 2 = Query Control)
    int tipo = 2;
    send(conexion_master, &tipo, sizeof(int), 0);

    t_paquete* paquete = crear_paquete(QUERY_INSTRUCCION);
    
    agregar_a_paquete(paquete, nombre_archivo, strlen(nombre_archivo) + 1);
    
    enviar_paquete(paquete, conexion_master);
    eliminar_paquete(paquete);


    send(conexion_master, &prioridad, sizeof(int), 0);
    
    log_info(logger_query, "## Solicitud de ejecución de Query: %s, prioridad: %d", nombre_archivo, prioridad);

    // 4. ESPERAR RESPUESTAS (Loop)
    while(1){
        char* mensaje = recibir_mensaje(conexion_master, logger_query);
        if (mensaje == NULL){
            log_error(logger_query, "Se cerro la conexion con el Master");
            break;
        }
        // Evitamos logs vacios
        if (strlen(mensaje) == 0 || strcmp(mensaje, "\n") == 0) {
            free(mensaje);
            continue;
        }
        if (strncmp(mensaje, "LECTURA", 7) == 0){
            log_info(logger_query, "## Lectura realizada: %s", mensaje + 8); 
        } else if (strncmp(mensaje, "FINALIZADA", 10) == 0) {
            char motivo[128];
            sscanf(mensaje, "FINALIZADA:%127[^\n]", motivo);
            log_info(logger_query, "## Query Finalizada - %s", motivo);
            free(mensaje);
            break;
        }

        free(mensaje);
    }

    terminar_programa(conexion_master, logger_query, config_query);
    return 0;
}