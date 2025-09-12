#include <comunicacion.h>

//FUNCIONES SERVIDOR.
int iniciar_servidor(char *puerto, t_log *logger)
{
	int socket_servidor;

	struct addrinfo hints, *servinfo;

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;//AF_UNSPEC SERIA PARA PROBAR EL TP EN ENTORNO REAL.
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_flags = AI_PASSIVE;

    int addrinfoRet = getaddrinfo(NULL, puerto, &hints, &servinfo);
	if (addrinfoRet != 0) {
		log_error(logger, "ERROR en la funcion getaddrinfo.");
	}
    // Creamos el socket del servidor
    socket_servidor = socket(servinfo->ai_family, servinfo->ai_socktype, servinfo->ai_protocol);
	if (socket_servidor == -1) {
		log_error(logger, "ERROR en la funcion socket.");
	}

    setsockopt(socket_servidor, SOL_SOCKET, SO_REUSEADDR, &(int){1}, sizeof(int));

    // Asociamos el socket a un puerto
    int bindRet = bind(socket_servidor, servinfo->ai_addr, servinfo->ai_addrlen);
	if (bindRet == -1) {
		log_error(logger, "ERROR en la funcion bind.");
	}

	// Escuchamos las conexiones entrantes
    int listenRet = listen(socket_servidor, SOMAXCONN);
    if(listenRet  == -1)
    {
        log_error(logger, "ERROR en la funcion listen.");
    }if else (listenRet == 0)
    {
        log_trace(logger, "Servidor listo para escuchar clientes.");
    }

	freeaddrinfo(servinfo);

	return socket_servidor;
}

int esperar_cliente(int socket_servidor, t_log* logger)
{
	// Aceptamos un nuevo cliente.
	int socket_cliente = accept(socket_servidor, NULL, NULL);
    if(socket_cliente == -1)
    {
        log_error(logger,"ERROR al conectarse un nuevo cliente");
        abort();
    }

	log_info(logger, "Se conecto un cliente!");
	return socket_cliente;
}

op_code recibir_operacion(int socket_cliente)
{
	op_code cod_op;
	if(recv(socket_cliente, &cod_op, sizeof(op_code), MSG_WAITALL) > 0)
		return cod_op;
	else
	{
		close(socket_cliente);
		return -1;
	}
}

void* recibir_buffer(int* size, int socket_cliente)
{
	void * buffer;

	recv(socket_cliente, size, sizeof(int), MSG_WAITALL);
	buffer = malloc(*size);
	recv(socket_cliente, buffer, *size, MSG_WAITALL);

	return buffer;
}

void recibir_mensaje(int socket_cliente, t_log *logger)
{
	int size;
	char* buffer = recibir_buffer(&size, socket_cliente);
	log_info(logger, "Recibi lo siguiente: %s", buffer);
	free(buffer);
}

//OK.
t_list* recibir_paquete(int socket_cliente)
{
	int size;
	int desplazamiento = 0;
	void * buffer;
	t_list* valores = list_create();
	int tamanio;

	buffer = recibir_buffer(&size, socket_cliente);
	while(desplazamiento < size)
	{
		memcpy(&tamanio, buffer + desplazamiento, sizeof(int));
		desplazamiento+=sizeof(int);
		char* valor = malloc(tamanio);
		memcpy(valor, buffer+desplazamiento, tamanio);
		desplazamiento+=tamanio;
		list_add(valores, valor);
	}
	free(buffer);
	return valores;
}

//FUNCIONES CLIENTE.
int crear_conexion(char *ip, char* puerto, t_log *logger)
{
	struct addrinfo hints;
	struct addrinfo *server_info;

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_flags = AI_PASSIVE;

	int addrinfoRet = getaddrinfo(ip, puerto, &hints, &server_info);
	if (addrinfoRet != 0) {
		log_error(logger, "ERROR en la funcion getaddrinfo.");
	}
	// Creamos el socket.
	int socket_cliente = socket(server_info->ai_family, server_info->ai_socktype, server_info->ai_protocol);
	if (socket_cliente == -1) {
		log_error(logger, "ERROR en la funcion socket.");
	}
	// Conectamos el socket
	int connectRet = connect(socket_cliente, server_info->ai_addr, server_info->ai_addrlen);
	if(connectRet == -1)
	{
	log_error(logger,"ERROR en la funcion connect.")
	}
	freeaddrinfo(server_info);

	return socket_cliente;
}

//Igual que el tp0 OK.
void* serializar_paquete(t_paquete* paquete, int bytes)
{
	void * serializar = malloc(bytes);
	int desplazamiento = 0;

	memcpy(serializar + desplazamiento, &(paquete->codigo_operacion), sizeof(int));
	desplazamiento+= sizeof(int);
	memcpy(serializar + desplazamiento, &(paquete->buffer->size), sizeof(int));
	desplazamiento+= sizeof(int);
	memcpy(serializar + desplazamiento, paquete->buffer->stream, paquete->buffer->size);
	desplazamiento+= paquete->buffer->size;

	return serializar;
}

//Igual que el tp0 OK.
void enviar_mensaje(char* mensaje, int socket_cliente)
{
	t_paquete* paquete = malloc(sizeof(t_paquete));

	paquete->codigo_operacion = MENSAJE;
	paquete->buffer = malloc(sizeof(t_buffer));
	paquete->buffer->size = strlen(mensaje) + 1;
	paquete->buffer->stream = malloc(paquete->buffer->size);
	memcpy(paquete->buffer->stream, mensaje, paquete->buffer->size);

	int bytes = paquete->buffer->size + 2*sizeof(int);

	void* a_enviar = serializar_paquete(paquete, bytes);

	send(socket_cliente, a_enviar, bytes, 0);

	free(a_enviar);
	eliminar_paquete(paquete);
}

//OK.
t_buffer crear_buffer()
{
	t_buffer *buffer = malloc(sizeof(t_buffer));

	assert(buffer != NULL); //Comprobar que no sea nulo.

	paquete->buffer->size = 0;
	paquete->buffer->stream = NULL;
	
	return buffer;
}
//OK.
t_paquete* crear_paquete(op_code codigo)
{
	t_paquete* paquete = malloc(sizeof(t_paquete));
	paquete->codigo_operacion = codigo;
	paquete->buffer = crearBuffer();
	return paquete;
}
//OK.
void agregar_a_paquete(t_paquete* paquete, void* valor, int tamanio)
{
	paquete->buffer->stream = realloc(paquete->buffer->stream, paquete->buffer->size + tamanio + sizeof(int));
	memcpy(paquete->buffer->stream + paquete->buffer->size, &tamanio, sizeof(int));
	memcpy(paquete->buffer->stream + paquete->buffer->size + sizeof(int), valor, tamanio);

	paquete->buffer->size += tamanio + sizeof(int);
}

//OK.
void enviar_paquete(t_paquete* paquete, int socket_cliente)
{
	int bytes = paquete->buffer->size + 2*sizeof(int);
	void* a_enviar = serializar_paquete(paquete, bytes);

	send(socket_cliente, a_enviar, bytes, 0);

	free(a_enviar);
}

//OK.
void eliminar_paquete(t_paquete* paquete)
{
	free(paquete->buffer->stream);
	free(paquete->buffer);
	free(paquete);
}
//OK.
void liberar_conexion(int socket_cliente)
{
	close(socket_cliente);
}
